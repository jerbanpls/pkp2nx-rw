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
#include <memory>
#include <optional>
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

// The dialogs that are open, the one on top last. What they do with an answer
// is kept here and not in their views, which are gone by then.
enum class Answer
{
    No,
    Yes,
    Other,
};
struct OpenDialog
{
    brls::View* root;
    bool enterYes; // Enter without a focused button means yes
    std::function<void()> collect, onYes, onOther;
};
std::vector<OpenDialog> g_dialogs;

// --- drawing ---------------------------------------------------------------

struct Area
{
    float x, y, w, h;

    Area inset(float by) const { return {x + by, y + by, w - 2 * by, h - 2 * by}; }
    float middle() const { return y + h / 2.0f; }
};

void fillBox(NVGcontext* vg, const Area& at, float radius, NVGcolor c)
{
    nvgBeginPath(vg);
    if (radius > 0.0f)
        nvgRoundedRect(vg, at.x, at.y, at.w, at.h, radius);
    else
        nvgRect(vg, at.x, at.y, at.w, at.h);
    nvgFillColor(vg, c);
    nvgFill(vg);
}

void strokeBox(NVGcontext* vg, const Area& at, float radius, float thick, NVGcolor c)
{
    nvgBeginPath(vg);
    nvgRoundedRect(vg, at.x, at.y, at.w, at.h, radius);
    nvgStrokeColor(vg, c);
    nvgStrokeWidth(vg, thick);
    nvgStroke(vg);
}

// Writes and measures in one font. What it changes in nanovg's state (and what
// is changed while it lives) is put back at its end.
class Pen
{
  public:
    Pen(NVGcontext* context, int font, float size, int align) : vg(context)
    {
        nvgSave(vg);
        nvgFontFaceId(vg, font);
        nvgFontSize(vg, size);
        nvgTextAlign(vg, align);
    }
    Pen(NVGcontext* context, Face face, float size) // for a line, y is its middle
        : Pen(context, fontId(face), size, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE)
    {
    }
    Pen(const Pen&)            = delete;
    Pen& operator=(const Pen&) = delete;
    ~Pen() { nvgRestore(vg); }

    void ink(NVGcolor c) { nvgFillColor(vg, c); }
    void write(float x, float y, const std::string& s) { nvgText(vg, x, y, s.c_str(), nullptr); }
    // Of the first `bytes` of a text.
    float width(const std::string& s, size_t bytes) const
    {
        return nvgTextBounds(vg, 0, 0, s.c_str(), s.c_str() + bytes, nullptr);
    }
    float width(const std::string& s) const { return width(s, s.size()); }

  private:
    NVGcontext* vg;
};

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

void closeTopDialog(Answer answer)
{
    if (g_dialogs.empty())
        return;
    OpenDialog dialog = std::move(g_dialogs.back());
    g_dialogs.pop_back();

    // Its views go with the activity: read them now.
    if (dialog.collect)
        dialog.collect();
    if (g_editing && isDescendantOf(g_editing, dialog.root))
        g_editing->endEdit(false);

    std::function<void()> then;
    if (answer == Answer::Yes)
        then = std::move(dialog.onYes);
    else if (answer == Answer::Other)
        then = std::move(dialog.onOther);
    brls::Application::popActivity(brls::TransitionAnimation::NONE, [then]() {
        if (then)
            then();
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
                Answer answer = g_dialogs.back().enterYes ? Answer::Yes : Answer::No;
                brls::sync([answer]() { closeTopDialog(answer); });
            }
            return 0;
        }

        if (sym == SDLK_ESCAPE)
        {
            if (!g_dialogs.empty())
            {
                brls::sync([]() { closeTopDialog(Answer::No); });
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
            fillBox(vg, {x, y + height - 1.0f, width, 1.0f}, 0.0f, a(color::line()));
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

// The look that panels, dialogs and the like share.
void giveFrame(brls::Box* b, NVGcolor fill, NVGcolor border, float radius)
{
    b->setBackgroundColor(fill);
    b->setBorderColor(border);
    b->setBorderThickness(1.0f);
    b->setCornerRadius(radius);
}

struct DialogSpec
{
    std::string title, message;
    std::string no = "Cancel", other, yes; // a button with no label is left out
    Kind yesKind         = Kind::Primary;
    bool enterYes        = true;
    brls::View* content  = nullptr;
    float width          = 0.0f; // 0: by the number of buttons
    std::function<void()> collect, onYes, onOther;
};

void openDialog(DialogSpec spec)
{
    auto* buttons = hbox();
    buttons->setMarginTop(gap::xl);
    buttons->setJustifyContent(brls::JustifyContent::FLEX_END);
    auto offer = [buttons](const std::string& label, Kind kind, Answer answer) -> Button* {
        if (label.empty())
            return nullptr;
        auto* b = button(label, kind, [answer]() { closeTopDialog(answer); });
        add(buttons, b, gap::s);
        return b;
    };
    Button* no = offer(spec.no, Kind::Secondary, Answer::No);
    offer(spec.other, Kind::Secondary, Answer::Other);
    Button* yes = offer(spec.yes, spec.yesKind, Answer::Yes);

    float width = spec.width;
    if (width <= 0.0f)
    {
        bool three = buttons->getChildren().size() >= 3;
        width      = three ? 3 * BUTTON_WIDTH + 2 * gap::s + 2 * gap::xl : 460.0f;
    }

    auto* card = vbox();
    giveFrame(card, color::panel(), nvgRGB(58, 68, 74), RADIUS);
    card->setPadding(gap::xl, gap::xl, gap::xl, gap::xl);
    card->setWidth(width);
    card->addView(heading(spec.title));
    if (!spec.message.empty())
        add(card, body(spec.message), gap::s);
    if (spec.content)
        add(card, spec.content, gap::l);
    card->addView(buttons);

    auto* root = new DialogRoot();
    root->addView(card);

    // The page below keeps neither the keyboard nor its focus.
    if (g_editing)
        g_editing->endEdit(true);
    if (g_parkingFocus)
        brls::Application::giveFocus(g_parkingFocus);

    g_dialogs.push_back({root, spec.enterYes, std::move(spec.collect), std::move(spec.onYes),
                         std::move(spec.onOther)});
    brls::Application::pushActivity(new DialogActivity(root), brls::TransitionAnimation::NONE);

    if (auto* field = dynamic_cast<TextField*>(spec.content))
        field->beginEdit();
    else
        brls::Application::giveFocus(no && !spec.enterYes ? no : yes);
}

// A negative fraction: how far it is is not known, a piece runs along the bar.
void drawBar(NVGcontext* vg, const Area& bar, float fraction, float opacity)
{
    const float round = bar.h / 2.0f;
    fillBox(vg, bar, round, color::alpha(color::field(), opacity));

    Area part = bar;
    if (!(fraction >= 0.0f))
    {
        constexpr double LAP = 1.6; // seconds
        part.w               = bar.w * 0.28f;
        float way            = static_cast<float>(std::fmod(nowSeconds(), LAP) / LAP);
        part.x               = bar.x - part.w + (bar.w + part.w) * way;
        brls::Application::setActiveEvent(true); // keep drawing
    }
    else
    {
        part.w = bar.w * std::min(fraction, 1.0f);
    }
    if (part.w <= 0.5f)
        return;
    nvgSave(vg);
    nvgIntersectScissor(vg, bar.x, bar.y, bar.w, bar.h);
    fillBox(vg, part, round, color::alpha(color::accent(), opacity));
    nvgRestore(vg);
}

// borealis' highlight, click animation and sounds are for a gamepad.
void takeFocusQuietly(brls::View* v)
{
    v->setFocusable(true);
    v->setHideHighlight(true);
    v->setHideClickAnimation(true);
}

void onTap(brls::View* v, std::function<void(const brls::TapGestureStatus&)> f)
{
    auto quiet = [f = std::move(f)](brls::TapGestureStatus status, brls::Sound* sound) {
        if (sound)
            *sound = brls::SOUND_NONE;
        f(status);
    };
    v->addGestureRecognizer(new brls::TapGestureRecognizer(quiet));
}

// The ring of a view that has the focus, once the keyboard is used.
void ringIfFocused(brls::View* v, NVGcontext* vg, const Area& at)
{
    if (v->isFocused() && focusVisible())
        drawFocusRing(vg, at.x, at.y, at.w, at.h, CONTROL_RADIUS);
}

// A font of the app's own, the regular one when it does not load.
int ownFont(const std::string& name, const std::string& file)
{
    if (!brls::Application::loadFontFromFile(name, file))
        return g_fontRegular;
    return brls::Application::getFont(name);
}

// Where borealis found no Chinese or Korean font, one of the system's is used.
int addSystemCjkFont()
{
    const bool covered =
        brls::Application::getFont(brls::FONT_CHINESE_SIMPLIFIED) != brls::FONT_INVALID ||
        brls::Application::getFont(brls::FONT_KOREAN_REGULAR) != brls::FONT_INVALID;
    if (covered)
        return brls::FONT_INVALID;

    const std::string path = findSystemCjkFont();
    if (path.empty() || !brls::Application::loadFontFromFile("o2n-cjk", path))
    {
        brls::Logger::warning("desk: no CJK font found; such text shows as boxes");
        return brls::FONT_INVALID;
    }
    const int added = brls::Application::getFont("o2n-cjk");
    NVGcontext* vg  = brls::Application::getNVGContext();
    if (vg && added >= 0 && g_fontRegular >= 0)
        nvgAddFallbackFontId(vg, g_fontRegular, added);
    brls::Logger::info("desk: CJK text from {}", path);
    return added;
}

// The app's own fonts have Latin letters only: the rest comes from borealis' fonts.
void addFallbacks(int systemCjk)
{
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg)
        return;
    const int others[] = {
        g_fontRegular,
        brls::Application::getFont(brls::FONT_CHINESE_SIMPLIFIED),
        brls::Application::getFont(brls::FONT_CHINESE_TRADITIONAL),
        brls::Application::getFont(brls::FONT_KOREAN_REGULAR),
        systemCjk,
        brls::Application::getFont(brls::FONT_EMOJI),
        g_fontIcons,
    };
    for (const int own : {g_fontSemiBold, g_fontMono})
    {
        const bool loaded = own >= 0 && own != g_fontRegular;
        if (!loaded)
            continue;
        for (const int other : others)
        {
            if (other >= 0 && other != own)
                nvgAddFallbackFontId(vg, own, other);
        }
    }
}

void loadFonts()
{
    g_fontRegular  = brls::Application::getFont(brls::FONT_REGULAR);
    g_fontIcons    = brls::Application::getFont(brls::FONT_MATERIAL_ICONS);
    g_fontSemiBold = ownFont("o2n-semibold", BRLS_ASSET("font/semibold.ttf"));
    g_fontMono     = ownFont("o2n-mono", BRLS_ASSET("font/mono.ttf"));
    addFallbacks(addSystemCjkFont());
}

void createCursors()
{
    // In the order the cursor in use is named by.
    constexpr SDL_SystemCursor kShapes[] = {SDL_SYSTEM_CURSOR_ARROW, SDL_SYSTEM_CURSOR_HAND,
                                            SDL_SYSTEM_CURSOR_IBEAM};
    int at = 0;
    for (const SDL_SystemCursor shape : kShapes)
        g_cursors[at++] = SDL_CreateSystemCursor(shape);
}

// The window starts at one size everywhere. On a small laptop the title bar and
// the task bar leave less than that, and the lowest buttons were out of reach.
void fitToScreen(SDL_Window* window)
{
    SDL_Rect room{};
    if (SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(window), &room) != 0)
        return;
    int top = 0, left = 0, bottom = 0, right = 0;
    SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right); // all 0 where it is not known
    int width = 0, height = 0;
    SDL_GetWindowSize(window, &width, &height);
    const int mostWidth = room.w - left - right, mostHeight = room.h - top - bottom;
    if (width <= mostWidth && height <= mostHeight)
        return;
    width  = std::min(width, mostWidth);
    height = std::min(height, mostHeight);
    SDL_SetWindowSize(window, width, height);
    SDL_SetWindowPosition(window, room.x + left + (mostWidth - width) / 2,
                          room.y + top + (mostHeight - height) / 2);
    // borealis draws at the old size until it hears of the new one, and it
    // listens only for a change that a person made.
    SDL_Event event{};
    event.type            = SDL_WINDOWEVENT;
    event.window.windowID = SDL_GetWindowID(window);
    event.window.event    = SDL_WINDOWEVENT_RESIZED;
    event.window.data1    = width;
    event.window.data2    = height;
    SDL_PushEvent(&event);
}
} // namespace

void install()
{
    loadFonts();
    createCursors();

    SDL_Window* const window = SDL_GL_GetCurrentWindow();
    if (window)
    {
        SDL_SetWindowMinimumSize(window, 960, 600);
        fitToScreen(window);
    }
    SDL_StopTextInput();
    SDL_SetEventFilter(sdlEventFilter, nullptr);

    brls::Application::getRunLoopEvent()->subscribe([]() {
        // Keep frames coming while the caret blinks or a tooltip waits.
        if (g_editing || g_tipTarget)
            brls::Application::setActiveEvent(true);
    });
    brls::Application::getWindowSizeChangedEvent()->subscribe([]() { updateLogicalCanvas(); });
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
    constexpr double DELAY = 0.6;
    constexpr float WRAP = 520.0f, PAD_X = 10.0f, PAD_Y = 6.0f, EDGE = 8.0f;
    if (!g_tipTarget || root != topRoot() || nowSeconds() - g_tipSince < DELAY)
        return;
    const std::string& say = g_tipTarget->tip;
    if (say.empty())
        return;

    Pen pen(vg, fontId(Face::Regular), size::caption, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    float box[4] = {}; // left, top, right, bottom
    nvgTextBoxBounds(vg, 0, 0, WRAP, say.c_str(), nullptr, box);
    Area at{g_mouse.x + 12.0f, g_mouse.y + 20.0f, box[2] - box[0] + 2 * PAD_X,
            box[3] - box[1] + 2 * PAD_Y};
    // Moved left if it does not fit, or above the pointer.
    const float right = brls::Application::contentWidth - EDGE;
    const float low   = brls::Application::contentHeight - EDGE;
    if (at.x + at.w > right)
        at.x = std::max(EDGE, right - at.w);
    if (at.y + at.h > low)
        at.y = std::max(EDGE, g_mouse.y - at.h - EDGE);

    fillBox(vg, at, 6.0f, nvgRGB(44, 53, 59));
    strokeBox(vg, at, 6.0f, 1.0f, nvgRGB(62, 73, 80));
    pen.ink(color::text());
    nvgTextBox(vg, at.x + PAD_X, at.y + PAD_Y, WRAP, say.c_str(), nullptr);
}

void setParkingFocus(brls::View* v)
{
    g_parkingFocus = v;
}

void drawFocusRing(NVGcontext* vg, float x, float y, float w, float h, float radius)
{
    constexpr float OUT = 3.0f;
    strokeBox(vg, Area{x, y, w, h}.inset(-OUT), radius + OUT, 2.0f, color::alpha(color::accent(), 0.9f));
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
    Pen pen(vg, g_fontIcons, sz, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    pen.ink(c);
    pen.write(cx, cy, utf8Encode(codepoint));
}

Text::Text(const std::string& value, float sz, NVGcolor c, Face face)
{
    setAutoAnimate(false); // a long text does not scroll by itself
    setLineHeight(1.45f);
    setFontSize(sz);
    setTextColor(c);
    setText(value);
    setFace(face);
}

void Text::setFace(Face face)
{
    if (int id = fontId(face); id >= 0)
        font = id;
    invalidate();
}

Text* text(const std::string& value, float sz, NVGcolor c, Face face)
{
    return new Text(value, sz, c, face);
}

Text* pageTitle(const std::string& value)
{
    return new Text(value, size::title, color::text(), Face::SemiBold);
}

Text* heading(const std::string& value)
{
    return new Text(value, size::lead, color::text(), Face::SemiBold);
}

Text* body(const std::string& value)
{
    auto* paragraph = new Text(value, size::body, color::text2(), Face::Regular);
    paragraph->setIsWrapping(true);
    return paragraph;
}

Text* caption(const std::string& value)
{
    return new Text(value, size::caption, color::text3(), Face::Regular);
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

PathText::PathText(const std::string& p, float sz, NVGcolor c) : fontSize(sz), textColor(c)
{
    setPath(p);
    setHeight(std::ceil(sz * 1.45f));
    // As wide as there is room, whatever the path is.
    setGrow(1.0f);
    setShrink(1.0f);
    setMinWidth(0.0f);
}

void PathText::setPath(const std::string& p)
{
    path = tip = p;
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
    Pen pen(vg, Face::Regular, fontSize);
    pen.ink(a(textColor));
    pen.write(x, y + height / 2.0f, fitMiddle(vg, homeShort(path), width));
}

Icon::Icon(uint32_t cp, float sz, NVGcolor c) : iconSize(sz)
{
    setIcon(cp, c);
    setDimensions(sz, sz);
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
    takeFocusQuietly(this);
    onTap(this, [this](const brls::TapGestureStatus& tap) {
        const bool up   = tap.state == brls::GestureState::END;
        const bool down = tap.state == brls::GestureState::UNSURE ||
                          tap.state == brls::GestureState::START ||
                          tap.state == brls::GestureState::STAY;
        pressed = enabled && down;
        if (enabled && up)
            clickSoon();
    });
    auto fromGamepad = [this](brls::View*) {
        if (enabled)
            clickSoon();
        return enabled;
    };
    registerAction("", brls::BUTTON_A, fromGamepad, true);
}

Pressable::~Pressable()
{
    g_livePressables.erase(this);
    if (g_tipTarget == this)
        g_tipTarget = nullptr;
}

// Not while borealis still walks the views, as a click may remove them, this
// one too.
void Pressable::clickSoon()
{
    brls::sync([this]() {
        if (g_livePressables.count(this))
            click();
    });
}

void Pressable::allow(bool on)
{
    enabled = on;
    pressed = pressed && on;
}

void Pressable::setEnabled(bool on)
{
    allow(on);
    setAlpha(on ? 1.0f : 0.4f);
}

void Pressable::hold(double seconds)
{
    heldUntil = std::max(heldUntil, nowSeconds() + seconds);
}

void Pressable::click()
{
    if (!enabled || !onClick || nowSeconds() < heldUntil)
        return;
    // A copy: the click may destroy this view.
    auto action = onClick;
    action();
}

namespace
{
// Buttons and checks: a row of the controls' height with its parts centred.
void layOutAsControl(brls::Box* control)
{
    control->setHeight(CONTROL_HEIGHT);
    control->setAxis(brls::Axis::ROW);
    control->setAlignItems(brls::AlignItems::CENTER);
}
} // namespace

Button::Button(const std::string& lbl, Kind k, std::function<void()> cb)
    : Pressable(std::move(cb)), label(text(lbl, size::body, color::text(), Face::SemiBold)), kind(k)
{
    layOutAsControl(this);
    setJustifyContent(brls::JustifyContent::CENTER);
    setShrink(0.0f);
    setPadding(0.0f, BUTTON_PAD, 0.0f, BUTTON_PAD);
    label->setSingleLine(true);
    addView(label);
    fit();
    restyle();
}

void Button::setLabel(const std::string& lbl)
{
    label->setText(lbl);
    if (!inGroup)
        fit();
}

void Button::setKind(Kind k)
{
    kind = k;
    restyle();
}

void Button::setSelected(bool on)
{
    selected = on;
    restyle();
}

// Dimmed by its colors, not as a whole: its field stays as it is.
void Button::setEnabled(bool on)
{
    allow(on);
    restyle();
}

void Button::restyle()
{
    NVGcolor c = color::text();
    if (!enabled)
        c = color::text3();
    else if (kind == Kind::Primary)
        c = color::onAccent();
    else if (kind == Kind::Danger)
        c = color::bad();
    else if (kind == Kind::Ghost && !selected)
        c = color::text2();
    label->setTextColor(c);
}

// One of two widths, so that buttons line up. A label too long for the first
// gets the room of two buttons.
void Button::fit()
{
    float need = 0.0f;
    if (NVGcontext* vg = brls::Application::getNVGContext())
        need = Pen(vg, Face::SemiBold, size::body).width(label->getFullText());
    setWidth(need > BUTTON_WIDTH - 2 * BUTTON_PAD ? BUTTON_WIDTH_WIDE : BUTTON_WIDTH);
}

void Button::joinGroup(float width)
{
    inGroup = true;
    label->setFace(Face::Regular);
    setDimensions(width, CONTROL_HEIGHT - 6.0f);
    setMinWidth(0.0f);
}

void Button::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                  brls::FrameContext* ctx)
{
    const NVGcolor down = nvgRGB(46, 58, 74);
    const bool over     = enabled && hovered(this);
    std::optional<NVGcolor> fill, border;
    switch (kind)
    {
    case Kind::Primary:
        fill = over && !pressed ? color::accentHover() : color::accent();
        break;
    case Kind::Secondary:
        fill   = pressed ? down : over ? nvgRGB(42, 52, 66) : color::field();
        border = over ? nvgRGB(62, 78, 98) : color::line();
        break;
    case Kind::Danger:
        fill   = pressed ? down : over ? color::alpha(color::bad(), 0.14f) : color::field();
        border = color::alpha(color::bad(), 0.45f);
        break;
    case Kind::Ghost:
        if (pressed)
            fill = down;
        else if (selected)
            fill = nvgRGB(40, 50, 64);
        else if (over)
            fill = color::field();
        break;
    }
    if (!enabled)
    {
        // All alike, but for those without a field of their own.
        fill.reset();
        border.reset();
        if (kind != Kind::Ghost)
        {
            fill   = color::field();
            border = color::line();
        }
    }

    const Area at{x, y, width, height};
    if (fill)
        fillBox(vg, at, CONTROL_RADIUS, a(*fill));
    if (border)
        strokeBox(vg, at.inset(0.5f), CONTROL_RADIUS, 1.0f, a(*border));
    Pressable::draw(vg, x, y, width, height, style, ctx);
    ringIfFocused(this, vg, at);
}

ButtonRow::ButtonRow(int c) : brls::Box(brls::Axis::ROW), cells(c)
{
    setAlignItems(brls::AlignItems::FLEX_START);
    YGNodeStyleSetFlexWrap(ygNode, YGWrapWrap);
    YGNodeStyleSetGap(ygNode, YGGutterAll, gap::s);
    keepLines(cells > 0 ? 1 : 0);
}

void ButtonRow::add(brls::View* b)
{
    addView(b);
}

void ButtonRow::keepLines(int lines)
{
    setMinHeight(lines > 0 ? lines * CONTROL_HEIGHT + (lines - 1) * gap::s : 0.0f);
}

void ButtonRow::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                     brls::FrameContext* ctx)
{
    // The width is known only now, and with it how many buttons a line takes.
    if (std::fabs(width - laidFor) >= 1.0f)
    {
        laidFor = width;
        if (cells > 0 && width > 0.0f)
        {
            int inLine = static_cast<int>((width + gap::s) / (BUTTON_WIDTH + gap::s));
            inLine     = std::max(inLine, 1);
            keepLines((cells + inLine - 1) / inLine);
        }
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

namespace
{
constexpr float TICK_BOX = 18.0f; // the side of a check's box
}

Check::Check(const std::string& lbl, bool on, std::function<void(bool)> cb)
    : checked(on), onChange(std::move(cb))
{
    layOutAsControl(this);
    setAlignSelf(brls::AlignSelf::FLEX_START);
    // The box is drawn in the left padding, the label stands after it.
    setPadding(0.0f, gap::s, 0.0f, TICK_BOX + gap::s + 2.0f);
    auto* words = text(lbl);
    words->setSingleLine(true);
    addView(words);
    setOnClick([this]() {
        checked = !checked;
        if (auto tell = onChange)
            tell(checked);
    });
}

void Check::setChecked(bool on)
{
    checked = on;
}

void Check::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                 brls::FrameContext* ctx)
{
    constexpr float ROUND = 4.0f;
    const bool over       = enabled && hovered(this);
    const Area box{x + 1.0f, y + std::floor((height - TICK_BOX) / 2.0f), TICK_BOX, TICK_BOX};
    if (checked)
    {
        fillBox(vg, box, ROUND, a(over ? color::accentHover() : color::accent()));
        drawGlyph(vg, glyph::TICK, box.x + TICK_BOX / 2, box.middle(), 16.0f, a(color::onAccent()));
    }
    else
    {
        fillBox(vg, box, ROUND, a(over ? nvgRGB(48, 58, 64) : color::field()));
        strokeBox(vg, box, ROUND, 1.0f, a(over ? nvgRGB(86, 98, 106) : nvgRGB(70, 82, 90)));
    }
    Pressable::draw(vg, x, y, width, height, style, ctx);
    ringIfFocused(this, vg, {x - 3.0f, y + 2.0f, width + 3.0f, height - 4.0f});
}

Row::Row(std::function<void()> cb) : Pressable(std::move(cb))
{
    setAlignItems(brls::AlignItems::CENTER);
    setAxis(brls::Axis::ROW);
}

void Row::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
               brls::FrameContext* ctx)
{
    const Area at{x, y, width, height};
    if (pressed)
        fillBox(vg, at, CONTROL_RADIUS, a(nvgRGBA(255, 255, 255, 18)));
    else if (enabled && hovered(this))
        fillBox(vg, at, CONTROL_RADIUS, a(color::hover()));
    Pressable::draw(vg, x, y, width, height, style, ctx);
    ringIfFocused(this, vg, at.inset(1.0f));
}

// --- a line of text to type -------------------------------------------------

void EditLine::set(const std::string& s)
{
    text  = s;
    caret = text.size();
    all   = false;
}

void EditLine::selectAll()
{
    caret = text.size();
    all   = !text.empty();
}

void EditLine::type(const std::string& s)
{
    if (all)
        set("");
    text.insert(caret, s);
    caret += s.size();
}

void EditLine::erase(bool before)
{
    if (all)
    {
        set("");
        return;
    }
    const size_t from = before ? utf8Prev(text, caret) : caret;
    const size_t to   = before ? caret : utf8Next(text, caret);
    text.erase(from, to - from);
    caret = from;
}

void EditLine::moveTo(size_t at)
{
    caret = at;
    all   = false;
}

// From a selection the caret goes to the side of it that is meant.
void EditLine::step(bool back)
{
    if (all)
        moveTo(back ? 0 : text.size());
    else
        moveTo(back ? utf8Prev(text, caret) : utf8Next(text, caret));
}

TextField::TextField(const std::string& ph) : placeholder(ph)
{
    takeFocusQuietly(this);
    onTap(this, [this](const brls::TapGestureStatus& tap) {
        if (tap.state == brls::GestureState::END)
            beginEdit(tap.position.x);
    });
    setHeight(CONTROL_HEIGHT);
    setMinWidth(0.0f);
    setShrink(1.0f);
    setGrow(1.0f);
}

TextField::~TextField()
{
    if (isEditing())
        leave();
}

// The keyboard's text goes to no field any more.
void TextField::leave()
{
    g_editing = nullptr;
    SDL_StopTextInput();
}

void TextField::setText(const std::string& v)
{
    if (!isEditing())
        line.set(v);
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
    if (!on)
        endEdit(true);
    setAlpha(on ? 1.0f : 0.4f);
}

bool TextField::isEditing() const
{
    return g_editing == this;
}

// What is drawn: a dot for each character of a secret.
std::string TextField::shown() const
{
    if (!secret)
        return line.text;
    std::string dots;
    for (size_t i = 0; i < line.text.size(); i = utf8Next(line.text, i))
        dots += "\u2022";
    return dots;
}

// The place between two characters that is next to a click.
size_t TextField::caretFromX(float clickX)
{
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg)
        return line.text.size();
    const std::string drawn = shown();
    const auto ends = utf8Offsets(drawn), places = utf8Offsets(line.text);
    const float target = clickX - (lastX + TEXT_INSET) + scroll;
    Pen pen(vg, Face::Regular, size::body);
    float left = 0.0f;
    for (size_t i = 1; i < ends.size(); ++i)
    {
        const float right = pen.width(drawn, ends[i]);
        if (target < (left + right) * 0.5f)
            return places[i - 1];
        left = right;
    }
    return line.text.size();
}

void TextField::beginEdit(float clickX)
{
    if (!enabled)
        return;
    if (g_editing && !isEditing())
        g_editing->endEdit(true);
    g_editing = this;
    before    = line.text;
    if (clickX < 0.0f) // from the keyboard
        line.selectAll();
    else
        line.moveTo(caretFromX(clickX));
    SDL_StartTextInput();
    brls::Application::giveFocus(this);
    g_blinkStart = nowSeconds();
}

void TextField::endEdit(bool keep)
{
    if (!isEditing())
        return;
    leave();
    scroll   = 0.0f;
    line.all = false;
    if (!keep)
        line.set(before);
    else if (commit && line.text != before)
        brls::sync([tell = commit, text = line.text]() { tell(text); });
}

void TextField::handleText(const char* utf8)
{
    if (!utf8 || !*utf8)
        return;
    line.type(utf8);
    g_blinkStart = nowSeconds();
}

void TextField::paste()
{
    char* clip = SDL_GetClipboardText();
    if (!clip)
        return;
    std::string text = clip;
    SDL_free(clip);
    // It is one line.
    text.erase(std::remove_if(text.begin(), text.end(), [](char c) { return c == '\r' || c == '\n'; }),
               text.end());
    handleText(text.c_str());
}

// Is it a key that means something here?
bool TextField::handleKey(const SDL_Event& e)
{
    const SDL_Keycode code = e.key.keysym.sym;
    const Uint16 held      = e.key.keysym.mod;
    g_blinkStart           = nowSeconds(); // the caret shows while keys are pressed

    // Keys that end the typing.
    if (code == SDLK_ESCAPE)
    {
        endEdit(false);
        return true;
    }
    if (code == SDLK_TAB)
    {
        endEdit(true);
        g_focusVisible = true;
        moveFocus((held & KMOD_SHIFT) ? -1 : 1);
        return true;
    }
    if (code == SDLK_RETURN || code == SDLK_KP_ENTER)
    {
        endEdit(true);
        if (enter)
            brls::sync([f = enter]() { f(); });
        return true;
    }

    // Keys that move the caret or take a character out.
    if (code == SDLK_LEFT || code == SDLK_RIGHT)
    {
        line.step(code == SDLK_LEFT);
        return true;
    }
    if (code == SDLK_HOME || code == SDLK_END)
    {
        line.moveTo(code == SDLK_HOME ? 0 : line.text.size());
        return true;
    }
    if (code == SDLK_BACKSPACE || code == SDLK_DELETE)
    {
        line.erase(code == SDLK_BACKSPACE);
        return true;
    }

    // The clipboard, with Ctrl or Cmd.
    if (!(held & (KMOD_CTRL | KMOD_GUI)))
        return false;
    if (code == SDLK_v)
    {
        paste();
        return true;
    }
    if (code == SDLK_a)
    {
        line.selectAll();
        return true;
    }
    // A secret is never copied out.
    if (secret || (code != SDLK_c && code != SDLK_x))
        return false;
    SDL_SetClipboardText(line.text.c_str()); // the whole line, selected or not
    if (code == SDLK_x)
        line.set("");
    return true;
}

void TextField::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
                     brls::FrameContext*)
{
    const Area at{x, y, width, height};
    const bool editing = isEditing();
    lastX              = x;

    fillBox(vg, at, CONTROL_RADIUS, a(nvgRGB(17, 21, 24)));
    NVGcolor border = color::line();
    if (editing)
        border = color::accent();
    else if (enabled && hovered(this))
        border = nvgRGB(70, 82, 89);
    strokeBox(vg, at.inset(0.5f), CONTROL_RADIUS, editing ? 1.5f : 1.0f, a(border));

    {
        Pen pen(vg, Face::Regular, size::body);
        nvgIntersectScissor(vg, x + 8.0f, y, std::max(0.0f, width - 16.0f), height);
        const float left = x + TEXT_INSET, room = std::max(0.0f, width - 2 * TEXT_INSET);
        if (editing || (secret && !line.text.empty()))
        {
            drawLine(vg, left, at.middle(), room);
        }
        else if (line.text.empty())
        {
            pen.ink(a(color::text3()));
            pen.write(left, at.middle(), placeholder);
        }
        else
        {
            pen.ink(a(color::text()));
            pen.write(left, at.middle(), fitMiddle(vg, homeShort(line.text), room));
        }
    }

    if (editing)
    {
        // Where an input method puts its window.
        SDL_Rect place{static_cast<int>(x), static_cast<int>(y), static_cast<int>(width),
                       static_cast<int>(height)};
        SDL_SetTextInputRect(&place);
    }
    else
    {
        ringIfFocused(this, vg, at);
    }
}

// The text as it is edited: moved so far that the caret is seen.
void TextField::drawLine(NVGcontext* vg, float left, float middle, float room)
{
    Pen pen(vg, Face::Regular, size::body);
    const std::string drawn = shown();
    // The caret counts bytes of the text; a secret's dots have others.
    const auto places = utf8Offsets(line.text), ends = utf8Offsets(drawn);
    const auto place  = std::lower_bound(places.begin(), places.end(), line.caret);
    const float caretAt =
        pen.width(drawn, place == places.end() ? 0 : ends[place - places.begin()]);
    scroll = std::max(0.0f, std::min(std::max(scroll, caretAt - room), caretAt));
    left -= scroll;

    if (line.all && !drawn.empty())
        fillBox(vg, {left, middle - 10.0f, pen.width(drawn), 20.0f}, 0.0f,
                a(color::alpha(color::accent(), 0.35f)));
    pen.ink(a(color::text()));
    pen.write(left, middle, drawn);
    const bool blinkOn = std::fmod(nowSeconds() - g_blinkStart, 1.0) < 0.6;
    if (isEditing() && !line.all && blinkOn)
        fillBox(vg, {left + caretAt, middle - 9.0f, 1.5f, 18.0f}, 0.0f, a(color::text()));
}

PathField pathField(const std::string& placeholder,
                    std::function<void(std::function<void(const std::string&)>)> pick,
                    std::function<void(const std::string&)> commit)
{
    // A dialog that was cancelled gives "": no choice.
    auto picked = [commit](const std::string& path) {
        if (commit && !path.empty())
            commit(path);
    };
    PathField made;
    made.field = new TextField(placeholder);
    made.field->onCommit(commit);
    made.browse = button("Browse\u2026", Kind::Secondary, [pick, picked]() {
        if (pick)
            pick(picked);
    });
    made.box = hbox();
    add(made.box, made.field);
    add(made.box, made.browse, gap::s);
    return made;
}

namespace
{
constexpr float BAR_HEIGHT = 6.0f;
}

ProgressBar::ProgressBar()
{
    setGrow(1.0f);
    setHeight(BAR_HEIGHT);
}

void ProgressBar::setFraction(float f)
{
    fraction = f;
}

void ProgressBar::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
                       brls::FrameContext*)
{
    drawBar(vg, {x, y, width, height}, fraction, getAlpha());
}

Segmented::Segmented(const std::vector<std::string>& labels, int ch, std::function<void(int)> cb)
    : brls::Box(brls::Axis::ROW), onChange(std::move(cb))
{
    giveFrame(this, nvgRGB(17, 21, 24), color::line(), CONTROL_RADIUS + 2.0f);
    setPadding(3.0f, 3.0f, 3.0f, 3.0f);
    setAlignSelf(brls::AlignSelf::FLEX_START);
    setAlignItems(brls::AlignItems::CENTER);

    // All of one width, by the longest label.
    float need = 0.0f;
    if (NVGcontext* vg = brls::Application::getNVGContext())
    {
        Pen pen(vg, Face::Regular, size::body);
        for (const auto& label : labels)
            need = std::max(need, pen.width(label));
    }
    need        = std::ceil(need) + 2 * gap::m + 2.0f;
    float width = need > TAB_WIDTH ? std::max(TAB_WIDTH_WIDE, need) : TAB_WIDTH;

    for (const auto& label : labels)
    {
        auto choose = [this, i = static_cast<int>(buttons.size())]() {
            if (i == chosen)
                return;
            setChosen(i);
            if (onChange)
                onChange(i);
        };
        buttons.push_back(new Button(label, Kind::Ghost, choose));
        buttons.back()->joinGroup(width);
        add(this, buttons.back(), 2.0f);
    }
    setChosen(ch);
}

void Segmented::setChosen(int i)
{
    chosen = i;
    int at = 0;
    for (Button* b : buttons)
        b->setSelected(at++ == chosen);
}

void Segmented::setEnabled(bool on)
{
    for (Button* b : buttons)
        b->setEnabled(on);
}

namespace
{
brls::Box* boxOf(brls::Axis axis, brls::AlignItems items)
{
    auto* b = new brls::Box(axis);
    b->setAlignItems(items);
    return b;
}
} // namespace

brls::Box* vbox()
{
    return boxOf(brls::Axis::COLUMN, brls::AlignItems::STRETCH);
}

brls::Box* hbox()
{
    return boxOf(brls::Axis::ROW, brls::AlignItems::CENTER);
}

brls::View* spacer()
{
    auto* room = new brls::Box();
    room->setMinWidth(0.0f);
    room->setShrink(1.0f);
    room->setGrow(1.0f);
    return room;
}

brls::Box* panel()
{
    auto* b = vbox();
    giveFrame(b, color::panel(), color::line(), RADIUS);
    b->setPadding(gap::l, gap::xl, gap::l, gap::xl);
    return b;
}

brls::View* divider()
{
    auto* rule = new brls::Box();
    rule->setBackgroundColor(color::line());
    rule->setHeight(1.0f);
    return rule;
}

void add(brls::Box* box, brls::View* v, float before)
{
    // The space goes only between two views, along the box's axis.
    if (before > 0.0f && !box->getChildren().empty())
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
    // First the focus, the typing and the tooltip let go of what is about to be destroyed.
    brls::View* const focused = brls::Application::getCurrentFocus();
    const bool focusGoes      = focused && isDescendantOf(focused, box);
    if (focusGoes)
        brls::Application::giveFocus(keep ? keep : g_parkingFocus);
    const bool typingGoes = g_editing && isDescendantOf(g_editing, box);
    if (typingGoes)
        g_editing->endEdit(true);
    g_tipTarget = nullptr;
    box->clearViews(true);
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

namespace
{
// The arrow at the left of a page's title.
brls::View* backArrow(std::function<void()> back, const std::string& tip)
{
    auto* arrow = new Row(std::move(back));
    arrow->tip  = tip;
    arrow->addView(new Icon(glyph::BACK, 20.0f, color::text2()));
    arrow->setJustifyContent(brls::JustifyContent::CENTER);
    // A square that reaches into the page's margin.
    arrow->setWidth(CONTROL_HEIGHT);
    arrow->setHeight(CONTROL_HEIGHT);
    arrow->setMarginLeft(-gap::s);
    arrow->setMarginRight(gap::xs);
    return arrow;
}
} // namespace

PageHead pageHead(brls::Box* header, const std::string& title, bool withMeta,
                  std::function<void()> back, const std::string& backTip)
{
    PageHead head{};
    auto* top = hbox();
    top->setHeight(CONTROL_HEIGHT);
    header->addView(top);

    if (back)
    {
        head.back = backArrow(std::move(back), backTip);
        top->addView(head.back);
    }

    head.title = pageTitle(title);
    head.title->setShrink(1.0f);
    head.title->setSingleLine(true);
    top->addView(head.title);
    top->addView(spacer());

    head.actions = hbox();
    head.actions->setShrink(0.0f);
    top->addView(head.actions);

    if (withMeta)
    {
        head.meta = caption(" ");
        head.meta->setMarginTop(gap::xs);
        head.meta->setSingleLine(true);
        header->addView(head.meta);
    }
    return head;
}

Columns::Columns(float bp, float sw, float sg)
    : main(vbox()), side(vbox()), breakpoint(bp), sideWidth(sw), stackGap(sg)
{
    for (brls::Box* column : {main, side})
    {
        column->setMinWidth(0.0f);
        addView(column);
    }
    main->setShrink(1.0f);
    side->setShrink(0.0f);
    arrange(false);
}

// Beside each other, or `side` below `main`.
void Columns::arrange(bool isWide)
{
    const bool halves = isWide && sideWidth <= 0.0f; // both grow from nothing
    wide              = isWide;
    setAxis(isWide ? brls::Axis::ROW : brls::Axis::COLUMN);
    setAlignItems(isWide ? brls::AlignItems::FLEX_START : brls::AlignItems::STRETCH);
    main->setGrow(isWide ? 1.0f : 0.0f);
    main->setWidth(halves ? 0.0f : brls::View::AUTO);
    side->setGrow(halves ? 1.0f : 0.0f);
    side->setWidth(halves ? 0.0f : isWide ? sideWidth : brls::View::AUTO);
    side->setMarginLeft(isWide ? gap::xl : 0.0f);
    side->setMarginTop(isWide ? 0.0f : stackGap);
}

void Columns::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                   brls::FrameContext* ctx)
{
    if (wide != (width >= breakpoint))
        arrange(!wide);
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
    setMinWidth(0.0f);
    setShrink(0.0f);
    setHeight(lines * LINE_HEIGHT);
}

void StatusLine::clear()
{
    setText("", textColor);
    tip.clear();
}

void StatusLine::setText(const std::string& t, NVGcolor c)
{
    progress  = false;
    textColor = c;
    value     = t;
    // It wraps where it has to, and nowhere else.
    std::replace(value.begin(), value.end(), '\n', ' ');
}

void StatusLine::setProgress(float f, const std::string& t)
{
    setText(t, color::text2());
    fraction = f;
    progress = true;
}

void StatusLine::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
                      brls::FrameContext*)
{
    // The bar and one line of text beside it, or as many lines as it has.
    const float end = x + width;
    int maxRows     = std::min(lines, 8);
    if (progress)
    {
        const Area bar{x, y + std::floor((LINE_HEIGHT - BAR_HEIGHT) / 2.0f),
                       std::min(200.0f, std::floor(width / 3.0f)), BAR_HEIGHT};
        drawBar(vg, bar, fraction, getAlpha());
        x += bar.w + gap::m;
        maxRows = 1;
    }
    tip.clear();
    if (value.empty())
        return;

    const float room = std::max(0.0f, end - x);
    Pen pen(vg, Face::Regular, size::body);
    pen.ink(a(textColor));
    NVGtextRow rows[8];
    const int count = nvgTextBreakLines(vg, value.c_str(), nullptr, room, rows, maxRows);
    float middle    = y + LINE_HEIGHT / 2.0f;
    for (int i = 0; i < count; ++i, middle += LINE_HEIGHT)
    {
        const NVGtextRow& row = rows[i];
        const bool more       = row.next && *row.next;
        if (i + 1 == maxRows && more)
        {
            // Cut off here: the whole text is in the tip.
            pen.write(x, middle, fitEnd(vg, row.start, room));
            tip = value;
        }
        else
        {
            nvgText(vg, x, middle, row.start, row.end);
        }
    }
}

// --- dialogs ----------------------------------------------------------------

void confirm(const std::string& title, const std::string& message, const std::string& yes,
             std::function<void()> onYes, bool danger, bool enterYes)
{
    DialogSpec d;
    d.title    = title;
    d.message  = message;
    d.yes      = yes;
    d.onYes    = std::move(onYes);
    d.yesKind  = danger ? Kind::Danger : Kind::Primary;
    d.enterYes = enterYes && !danger;
    openDialog(std::move(d));
}

void choose(const std::string& title, const std::string& message, const std::string& other,
            std::function<void()> onOther, const std::string& yes, std::function<void()> onYes)
{
    DialogSpec d;
    d.title   = title;
    d.message = message;
    d.other   = other;
    d.onOther = std::move(onOther);
    d.yes     = yes;
    d.onYes   = std::move(onYes);
    openDialog(std::move(d));
}

void alert(const std::string& title, const std::string& message)
{
    DialogSpec d;
    d.title   = title;
    d.message = message;
    d.no.clear();
    d.yes = "OK";
    openDialog(std::move(d));
}

void ask(const std::string& title, const std::string& message, const std::string& current,
         const std::string& ok, std::function<void(const std::string&)> done)
{
    auto* field = new TextField();
    field->setText(current);
    field->setGrow(0.0f); // the dialog is a column
    field->onEnter([]() { closeTopDialog(Answer::Yes); });

    DialogSpec d;
    d.title    = title;
    d.message  = message;
    d.content  = field;
    d.yes      = ok;
    auto typed = std::make_shared<std::string>();
    d.collect  = [field, typed]() { *typed = field->getText(); };
    d.onYes    = [done, typed]() {
        if (done)
            done(*typed);
    };
    openDialog(std::move(d));
}

void form(const std::string& title, brls::View* content, float width, const std::string& yes,
          Kind yesKind, std::function<void()> collect, std::function<void()> onYes)
{
    DialogSpec d;
    d.title    = title;
    d.content  = content;
    d.width    = width;
    d.yes      = yes;
    d.yesKind  = yesKind;
    d.enterYes = yesKind != Kind::Danger;
    d.collect  = std::move(collect);
    d.onYes    = std::move(onYes);
    openDialog(std::move(d));
}

} // namespace o2n::desk
