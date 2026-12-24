// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "paths.hpp"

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
#include <utility>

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

// In the order createCursors makes them.
enum Cursor
{
    ARROW,
    HAND,
    TYPING,
};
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
struct OpenDialog
{
    brls::View* root;
    bool enterYes; // Enter without a focused button means yes
    std::function<void()> read, onYes;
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

// The view itself or the nearest one around it for which `is` holds.
template <typename Is>
brls::View* outward(brls::View* v, Is is)
{
    while (v && !is(v))
        v = v->getParent();
    return v;
}

bool isDescendantOf(brls::View* v, brls::View* root)
{
    return root && outward(v, [root](brls::View* p) { return p == root; });
}

bool pointInView(brls::View* v, const brls::Point& at)
{
    const brls::Rect r = v->getFrame();
    return at.x >= r.getMinX() && at.x <= r.getMaxX() && at.y >= r.getMinY() && at.y <= r.getMaxY();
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

// --- text, by its characters (UTF-8) ---------------------------------------

bool startsCharacter(char c)
{
    return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
}

size_t characterBefore(const std::string& s, size_t at)
{
    while (at > 0 && !startsCharacter(s[--at]))
        ;
    return at;
}

size_t characterAfter(const std::string& s, size_t at)
{
    do
        ++at;
    while (at < s.size() && !startsCharacter(s[at]));
    return std::min(at, s.size());
}

// Where each character begins, and the end.
std::vector<size_t> characterPlaces(const std::string& s)
{
    std::vector<size_t> places;
    for (size_t at = 0; at < s.size(); at = characterAfter(s, at))
        places.push_back(at);
    places.push_back(s.size());
    return places;
}

// What goes from a text that is too wide: its end, or a part of the middle, as
// a path says most at its ends. A third of what stays is then in front.
enum class Cut
{
    End,
    Middle,
};

// The text, or as much of it as `room` holds with an ellipsis for the rest.
std::string cutToFit(NVGcontext* vg, const std::string& text, float room, Cut cut)
{
    const auto fits = [vg, room](const std::string& s) {
        return nvgTextBounds(vg, 0, 0, s.c_str(), nullptr, nullptr) <= room;
    };
    if (text.empty() || room <= 0.0f)
        return {};
    if (fits(text))
        return text;

    const auto places    = characterPlaces(text);
    const size_t count   = places.size() - 1;
    const auto shortened = [&](size_t kept) {
        const size_t front = cut == Cut::End ? kept : kept / 3;
        const size_t back  = kept - front;
        return text.substr(0, places[front]) + "\u2026" + text.substr(places[count - back]);
    };
    // Halves the span between a number of characters that fits and one that
    // does not, as all of them. None counts as fitting: the ellipsis is always
    // there.
    size_t good = 0, bad = count;
    while (bad - good > 1)
    {
        const size_t half = (good + bad) / 2;
        (fits(shortened(half)) ? good : bad) = half;
    }
    return shortened(good);
}

// --- fonts -----------------------------------------------------------------

#if !defined(_WIN32) && !defined(__APPLE__)
// What a command prints on its first line.
std::string firstLineOf(const char* command)
{
    char line[1024] = {};
    if (FILE* out = popen(command, "r"))
    {
        if (!std::fgets(line, sizeof(line), out))
            line[0] = '\0';
        pclose(out);
    }
    line[std::strcspn(line, "\r\n")] = '\0';
    return line;
}
#endif

// Files that can have the system's Chinese, Japanese and Korean letters, the
// best first.
std::vector<std::string> cjkFontFiles()
{
#ifdef _WIN32
    const char* windows      = std::getenv("SystemRoot");
    const std::string folder = std::string(windows && *windows ? windows : "C:\\Windows") + "\\Fonts\\";
    std::vector<std::string> files;
    for (const char* name : {"YuGothR.ttc", "meiryo.ttc", "msgothic.ttc", "msyh.ttc", "malgun.ttf"})
        files.push_back(folder + name);
    return files;
#elif defined(__APPLE__)
    return {
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        // Hiragino Kaku Gothic, by its Japanese name
        "/System/Library/Fonts/\xe3\x83\x92\xe3\x83\xa9\xe3\x82\xae\xe3\x83\x8e\xe8\xa7\x92"
        "\xe3\x82\xb4\xe3\x82\xb7\xe3\x83\x83\xe3\x82\xaf W3.ttc",
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
        "/Library/Fonts/Arial Unicode.ttf",
    };
#else
    // Noto where the distributions put it, then smaller fonts.
    std::vector<std::string> files;
    for (const char* folder : {"noto-cjk", "opentype/noto", "google-noto-cjk", "google-noto-sans-cjk-fonts"})
    {
        for (const char* name : {"NotoSansCJK-Regular.ttc", "NotoSansCJKjp-Regular.otf"})
            files.push_back(std::string("/usr/share/fonts/") + folder + "/" + name);
    }
    for (const char* file : {"truetype/droid/DroidSansFallbackFull.ttf", "droid/DroidSansFallbackFull.ttf",
                             "google-droid-sans-fonts/DroidSansFallbackFull.ttf",
                             "truetype/wqy/wqy-microhei.ttc", "wenquanyi/wqy-microhei/wqy-microhei.ttc"})
        files.push_back(std::string("/usr/share/fonts/") + file);
    return files;
#endif
}

// The first of them that is there, or "".
std::string findSystemCjkFont()
{
    const auto readable = [](const std::string& file) {
        return !file.empty() && std::ifstream(file, std::ios::binary).good();
    };
    for (const std::string& file : cjkFontFiles())
    {
        if (readable(file))
            return file;
    }
#if !defined(_WIN32) && !defined(__APPLE__)
    // Somewhere else, then: fontconfig knows. Starting it takes time.
    const std::string named = firstLineOf("fc-match -f '%{file}' ':lang=ja' 2>/dev/null");
    if (readable(named))
        return named;
#endif
    return {};
}

// --- what the pointer and the keyboard reach -------------------------------

bool isShown(brls::View* v)
{
    return v && v->getVisibility() == brls::Visibility::VISIBLE && v->getAlpha() > 0.0f;
}

// The innermost shown view at a point; of two that overlap the later one,
// which is drawn over the other.
brls::View* hitTest(brls::View* v, const brls::Point& at)
{
    if (!isShown(v) || !pointInView(v, at))
        return nullptr;
    auto* box = dynamic_cast<brls::Box*>(v);
    if (!box)
        return v;
    const auto& inside = box->getChildren();
    for (size_t i = inside.size(); i-- > 0;)
    {
        if (brls::View* hit = hitTest(inside[i], at))
            return hit;
    }
    return v;
}

// The views Tab goes to, in their order. What is inside a control is a part of
// it and no stop of its own.
void addStops(brls::View* v, std::vector<brls::View*>& stops)
{
    if (!isShown(v))
        return;
    auto* control   = dynamic_cast<Pressable*>(v);
    const bool stop = control ? control->isEnabled() : dynamic_cast<TextField*>(v) != nullptr;
    if (stop)
        stops.push_back(v);
    auto* box = dynamic_cast<brls::Box*>(v);
    if (stop || control || !box)
        return;
    for (brls::View* child : box->getChildren())
        addStops(child, stops);
}

// Scrolls the page around a view so that it can be seen, with a little space.
void scrollIntoView(brls::View* target)
{
    auto* page = dynamic_cast<brls::ScrollingFrame*>(outward(
        target->getParent(), [](brls::View* p) { return dynamic_cast<brls::ScrollingFrame*>(p) != nullptr; }));
    if (!page)
        return;
    const brls::Rect window = page->getFrame(), at = target->getFrame(); // both on the screen
    const float above = window.getMinY() + gap::l - at.getMinY();
    const float below = at.getMaxY() - (window.getMaxY() - gap::l);
    if (above > 0.0f || below > 0.0f)
        page->setContentOffsetY(std::max(0.0f, page->getContentOffsetY() + (above > 0.0f ? -above : below)), true);
}

// The view with the focus, if it is on the page or dialog on top.
brls::View* focusOnTop()
{
    brls::View* focused = brls::Application::getCurrentFocus();
    return isDescendantOf(focused, topRoot()) ? focused : nullptr;
}

// To the next stop (1) or the one before (-1), round the ends. With the focus
// nowhere it comes in at the first or the last.
void moveFocus(int step)
{
    std::vector<brls::View*> stops;
    addStops(topRoot(), stops);
    if (stops.empty())
        return;
    const int count = static_cast<int>(stops.size());
    int from        = 0;
    while (from < count && !isDescendantOf(brls::Application::getCurrentFocus(), stops[from]))
        ++from;
    if (from == count)
        from = step > 0 ? -1 : 0;
    brls::View* const to = stops[(from + step + count) % count];
    brls::Application::giveFocus(to);
    scrollIntoView(to);
}

void closeTopDialog(bool yes)
{
    if (g_dialogs.empty())
        return;
    OpenDialog dialog = std::move(g_dialogs.back());
    g_dialogs.pop_back();

    // Its views go with the activity: read them now.
    if (dialog.read)
        dialog.read();
    if (g_editing && isDescendantOf(g_editing, dialog.root))
        g_editing->endEdit(false);

    brls::Application::popActivity(brls::TransitionAnimation::NONE, [yes, then = dialog.onYes]() {
        if (yes && then)
            then();
    });
}

// Presses the control that has the focus, or starts typing in it. False if
// there is none, or none the user can see.
bool useFocused()
{
    if (!g_focusVisible)
        return false;
    brls::View* const focused = focusOnTop();
    if (auto* field = dynamic_cast<TextField*>(focused))
    {
        field->beginEdit();
        return true;
    }
    auto* control = dynamic_cast<Pressable*>(focused);
    if (!control || !control->isEnabled())
        return false;
    control->click();
    return true;
}

// A key press while no field is typed into. Dialogs are answered after the
// event: their views may not go while SDL and borealis are at work.
void keyPressed(const SDL_Keysym& key)
{
    const auto step = [](int direction) {
        // The first press only shows where the focus is.
        if (g_focusVisible || !focusOnTop())
            moveFocus(direction);
        g_focusVisible = true;
    };
    switch (key.sym)
    {
    case SDLK_TAB:
        step(key.mod & KMOD_SHIFT ? -1 : 1);
        break;
    case SDLK_DOWN:
    case SDLK_RIGHT:
        step(1);
        break;
    case SDLK_UP:
    case SDLK_LEFT:
        step(-1);
        break;
    case SDLK_SPACE:
        useFocused();
        break;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        if (!useFocused() && !g_dialogs.empty())
            brls::sync([yes = g_dialogs.back().enterYes]() { closeTopDialog(yes); });
        break;
    case SDLK_ESCAPE:
        if (!g_dialogs.empty())
            brls::sync([]() { closeTopDialog(false); });
        else if (g_escapeHandler)
            brls::sync(g_escapeHandler);
        break;
    default:
        break;
    }
}

// Whether an event is the app's alone. Of the keyboard borealis gets nothing:
// it would take the keys for a gamepad's buttons.
bool keepFromBorealis(const SDL_Event& e)
{
    switch (e.type)
    {
    case SDL_QUIT:
        return !g_bypassClose && g_closeGuard && g_closeGuard();

    case SDL_WINDOWEVENT:
        g_mouseInside = g_mouseInside && e.window.event != SDL_WINDOWEVENT_LEAVE;
        return false;
    case SDL_MOUSEMOTION:
        g_mouse        = sdlToLogical(e.motion.x, e.motion.y);
        g_mouseInside  = true;
        g_focusVisible = false;
        return false;
    case SDL_MOUSEBUTTONDOWN:
        g_focusVisible = false;
        if (g_editing && !pointInView(g_editing, sdlToLogical(e.button.x, e.button.y)))
            g_editing->endEdit(true);
        return false;

    case SDL_TEXTINPUT:
        if (g_editing)
            g_editing->handleText(e.text.text);
        return g_editing != nullptr;
    case SDL_TEXTEDITING:
        return g_editing != nullptr;
    case SDL_KEYDOWN:
        g_swallowedKeys.insert(e.key.keysym.scancode);
        if (g_editing)
            g_editing->handleKey(e);
        else
            keyPressed(e.key.keysym);
        return true;
    case SDL_KEYUP: // goes where its press went
        return g_swallowedKeys.erase(e.key.keysym.scancode) > 0;
    default:
        return false;
    }
}

// SDL asks about each event before it is queued: 0 drops it.
int sdlEventFilter(void* /*userdata*/, SDL_Event* e)
{
    return e && keepFromBorealis(*e) ? 0 : 1;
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
    return g_mouseInside && isDescendantOf(v, topRoot()) && pointInView(v, g_mouse);
}

namespace
{
// For whoever works on the look: what is under the pointer, from the inside out.
void logLayout(brls::View* hit)
{
    static const bool wanted = std::getenv("O2N_GUI_LAYOUT") != nullptr;
    if (!wanted)
        return;
    for (brls::View* v = hit; v; v = v->getParent())
    {
        const brls::Rect at = v->getFrame();
        brls::Logger::info("layout {} {:.0f},{:.0f} {:.0f}x{:.0f}", v->describe(), at.getMinX(),
                           at.getMinY(), at.getWidth(), at.getHeight());
    }
}

// The cursor over a view: that of the control it is in, if that can be used.
Cursor cursorOver(brls::View* hit)
{
    Cursor cursor = ARROW;
    outward(hit, [&cursor](brls::View* v) {
        if (auto* field = dynamic_cast<TextField*>(v))
            cursor = field->getAlpha() > 0.99f ? TYPING : ARROW; // else it is switched off
        else if (auto* control = dynamic_cast<Pressable*>(v))
            cursor = control->isEnabled() ? HAND : ARROW;
        return cursor != ARROW;
    });
    return cursor;
}

// The view's own tip, or that of the nearest one around it that has any.
Tipped* tipOver(brls::View* hit)
{
    return dynamic_cast<Tipped*>(outward(hit, [](brls::View* v) {
        auto* tipped = dynamic_cast<Tipped*>(v);
        return tipped && !tipped->tip.empty();
    }));
}
} // namespace

void beginFrame(brls::View* root)
{
    if (root != topRoot())
        return;
    brls::View* const hit = g_mouseInside ? hitTest(root, g_mouse) : nullptr;
    if (std::exchange(g_lastLayoutHit, hit) != hit)
        logLayout(hit);

    const Cursor cursor = cursorOver(hit);
    if (std::exchange(g_activeCursor, cursor) != cursor && g_cursors[cursor])
        SDL_SetCursor(g_cursors[cursor]);

    // It shows some time after the pointer came.
    Tipped* const tip = tipOver(hit);
    if (std::exchange(g_tipTarget, tip) != tip)
        g_tipSince = nowSeconds();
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
    // The font has its signs from U+E000 on, which UTF-8 writes in three bytes.
    const char sign[] = {static_cast<char>(0xE0 | codepoint >> 12),
                         static_cast<char>(0x80 | (codepoint >> 6 & 0x3F)),
                         static_cast<char>(0x80 | (codepoint & 0x3F))};
    pen.write(cx, cy, std::string(sign, sizeof(sign)));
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
    return gui::underHome(path, gui::homeFolder());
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
    pen.write(x, y + height / 2.0f, cutToFit(vg, homeShort(path), width, Cut::Middle));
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

namespace
{
// How a control's box is painted; without a colour that part is left out.
struct Look
{
    std::optional<NVGcolor> fill, border;
};

// The box of a button that can be used.
Look buttonLook(Kind kind, bool over, bool pressed, bool selected)
{
    const NVGcolor down = nvgRGB(46, 58, 74), field = color::field();
    switch (kind)
    {
    case Kind::Primary:
        return {over && !pressed ? color::accentHover() : color::accent(), {}};
    case Kind::Secondary:
        return {pressed ? down : over ? nvgRGB(42, 52, 66) : field,
                over ? nvgRGB(62, 78, 98) : color::line()};
    case Kind::Danger:
        return {pressed ? down : over ? color::alpha(color::bad(), 0.14f) : field,
                color::alpha(color::bad(), 0.45f)};
    case Kind::Ghost:
        break;
    }
    // Only words, until something happens to it.
    if (pressed)
        return {down, {}};
    if (selected)
        return {nvgRGB(40, 50, 64), {}};
    return over ? Look{field, {}} : Look{};
}
} // namespace

void Button::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                  brls::FrameContext* ctx)
{
    Look look;
    if (enabled)
        look = buttonLook(kind, hovered(this), pressed, selected);
    else if (kind != Kind::Ghost) // switched off all kinds look alike
        look = {color::field(), color::line()};

    const Area at{x, y, width, height};
    if (look.fill)
        fillBox(vg, at, CONTROL_RADIUS, a(*look.fill));
    if (look.border)
        strokeBox(vg, at.inset(0.5f), CONTROL_RADIUS, 1.0f, a(*look.border));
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
    const size_t from = before ? characterBefore(text, caret) : caret;
    const size_t to   = before ? caret : characterAfter(text, caret);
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
        moveTo(back ? characterBefore(text, caret) : characterAfter(text, caret));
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
    for (size_t i = 0; i < line.text.size(); i = characterAfter(line.text, i))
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
    const auto ends = characterPlaces(drawn), places = characterPlaces(line.text);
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
            pen.write(left, at.middle(), cutToFit(vg, homeShort(line.text), room, Cut::Middle));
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
    const auto places = characterPlaces(line.text), ends = characterPlaces(drawn);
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

PathField::PathField(const std::string& placeholder, std::function<void(Take)> choose, Take take)
    : brls::Box(brls::Axis::ROW), field(new TextField(placeholder)),
      browse(button("Browse\u2026", Kind::Secondary, [choose, take]() {
          choose([take](const std::string& path) {
              if (!path.empty()) // else the chooser was cancelled
                  take(path);
          });
      }))
{
    setAlignItems(brls::AlignItems::CENTER);
    field->onCommit(take);
    add(this, field);
    add(this, browse, gap::s);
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
            pen.write(x, middle, cutToFit(vg, row.start, room, Cut::End));
            tip = value;
        }
        else
        {
            nvgText(vg, x, middle, row.start, row.end);
        }
    }
}

// --- dialogs ----------------------------------------------------------------

void Dialog::open()
{
    const bool byEnter = enterYes && look != Kind::Danger;

    auto* card = vbox();
    giveFrame(card, color::panel(), nvgRGB(58, 68, 74), RADIUS);
    card->setPadding(gap::xl, gap::xl, gap::xl, gap::xl);
    card->setWidth(width);
    card->addView(heading(title));
    if (!message.empty())
        add(card, body(message), gap::s);
    if (content)
        add(card, content, gap::l);

    auto* answers = hbox();
    answers->setJustifyContent(brls::JustifyContent::FLEX_END);
    Button* first = nullptr; // has the focus, unless there is something to type
    if (!no.empty())
    {
        first = button(no, Kind::Secondary, []() { closeTopDialog(false); });
        add(answers, first);
    }
    auto* agree = button(yes, look, []() { closeTopDialog(true); });
    add(answers, agree, gap::s);
    if (byEnter || !first)
        first = agree;
    add(card, answers, gap::xl);

    auto* root = new DialogRoot();
    root->addView(card);

    // The page below keeps neither the keyboard nor its focus.
    if (g_editing)
        g_editing->endEdit(true);
    if (g_parkingFocus)
        brls::Application::giveFocus(g_parkingFocus);

    g_dialogs.push_back({root, byEnter, read, onYes});
    brls::Application::pushActivity(new DialogActivity(root), brls::TransitionAnimation::NONE);

    if (auto* typing = dynamic_cast<TextField*>(content))
        typing->beginEdit();
    else
        brls::Application::giveFocus(first);
}

void confirm(const std::string& title, const std::string& message, const std::string& yes,
             std::function<void()> onYes, bool danger, bool enterYes)
{
    Dialog question{title, message, yes, std::move(onYes)};
    question.look     = danger ? Kind::Danger : Kind::Primary;
    question.enterYes = enterYes;
    question.open();
}

void alert(const std::string& title, const std::string& message)
{
    Dialog news{title, message, "OK"};
    news.no.clear();
    news.open();
}

void ask(const std::string& title, const std::string& current, const std::string& ok,
         std::function<void(const std::string&)> done)
{
    auto* line = new TextField();
    line->setGrow(0.0f); // the dialog is a column
    line->setText(current);
    line->onEnter([]() { closeTopDialog(true); });

    auto answer = std::make_shared<std::string>();
    Dialog question{title, "", ok, [answer, done]() { done(*answer); }};
    question.content = line;
    question.read    = [answer, line]() { *answer = line->getText(); };
    question.open();
}

} // namespace o2n::desk
