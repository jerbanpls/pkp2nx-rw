// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_craft.cpp; changes marked "Switch port".
// Crafting search (#324): in the crafting screen a "(Y) Search" key guide sits in the screen's own key guide; Y asks for a word on the game's
// own keyboard (the one of name entry, filled with the current word), and the recipe list then keeps only the recipes whose item name holds
// that word (any case), on every tab and after the game's own Sort, until Cancel (the game's text check refuses an empty field) or until the
// screen closes. [pkp] craft_search (off by default). Nothing is shown or done during Link Play.
//
// How the game builds the list (upstream game-layer's notes, main 2.0.1a / 3.0.0 offsets as in the constants below):
//  * The crafting screen (every station) is one UI object (vtable main+0x34b3800); virtuals +0x38 (kScreenOpen: the screen opens) and
//    +0x48 (kScreenFrame: per frame while it shows, on a UI worker thread). Fields: +0x48 its child table (kChildOf), +0xa8 state
//    (1 = browsing the list; other values are its dialogs).
//  * The recipe grid is child element 0x1fd; its list model holds 12-byte entries {u32 0xb, u16 recipe id, u32 0} (cursor at +0x98).
//    kGridFill (grid, list, tab) fills it; the filter sits in the fill, at kFillIds (right after the ids came; the ids at [sp + 8], their
//    count at [sp + 0x10], w21 list, w20 tab): ids whose name does not match are dropped, so every list the game builds is filtered.
//  * Recipe -> name: the recipe table row's record [row + 8], u16 +0x12 = the result item; item table record +0x22 = name id; kNameOf
//    (name id, 0) = the singular name in the game's language (UTF-8).
//  * The keyboard: kAsk (mode 6, buf, size, options) is the game's blocking text request (name entry uses it).
//  * The button: the key guide widget (pkp_key_guide.h; this is a client) is fed set 26; key guide 158 ("Search") is put in the set's first
//    free slot and its part gets the Y icon (action 0x97) and the text "Search: <word>" while a word is active.
//  * Link Play: the key guide is left as the game has it and nothing is filtered.
//
// Switch port, what changed:
//  * Y: there is no PC host (hid::input_source). The runtime gives the mods the pads' held buttons (pkp_pad_buttons, pkp_mods.cpp, libnx
//    HidNpadButton bits, all connected pads OR'd); Y is bit 3 and a press is its rising edge, read in the screen's per-frame hook, only
//    while the screen browses with the Search prompt up (Y does nothing else in this screen: A Confirm, B Close, X Sort). It does not
//    follow a remap of the game's Y action. The mouse click on the key guide part is dropped (no pointer on the Switch).
//  * The crafting search is switched live (settings Key::CraftSearch): the hooks are always in; with the switch off they do nothing, the
//    Search entry leaves the key guide set at the next time the widget takes the set, and the filter stops at the next fill.
//  * No heap, newlib or libm on the game threads: fixed buffers instead of std::string / unordered_map / mutex / chrono / snprintf. The
//    name cache is a fixed array (recipe ids under kCache; a name is cut at kNameCap - 1 bytes). The reopen gap counts game frames.
//  * The scratch stack is not needed: by-pointer arguments are locals of the hook (guest addresses are real addresses).
#include "ui/pkp_craft.h"
#include "core/pkp_guest.h"
#include "core/pkp_language.h"
#include "core/pkp_items.h"
#include "ui/pkp_key_guide.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "core/pkp_tables.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#include "nxrt/dispatch.h"
#include "nxrt/hooks.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"

extern "C" uint64_t pkp_pad_buttons(void);   // Switch port: defined in pkp_mods.cpp

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kScreenOpen = M(0xfe6c94);       // entry: crafting screen virtual +0x38 (opens), x0 = the screen
constexpr uint64_t kScreenFrame = M(0xfe84e0);      // entry: crafting screen virtual +0x48 (per frame), x0 = the screen
constexpr uint64_t kFillIds = M(0xfecab8);          // inline in the grid fill 0x7100ef0b80, after the ids came
constexpr uint64_t kScreenVtable = M(0x34b3800);    // the vtable pointer the screen holds
using layout::kChildOf;
constexpr uint64_t kGridFill = M(0xfec5b4);         // (grid, list, tab, cursor, scroll)
constexpr uint64_t kGridShow = M(0xf69a68);         // (grid)
constexpr uint64_t kDetailShow = M(0xfe9500);       // (detail pane, recipe id)
constexpr uint64_t kAsk = M(0x1277be0);             // (mode, char* buf, size, options*) -> bit 0: OK
constexpr uint64_t kAlloc = M(0x1267d68);           // (allocator, 3, size, align, tag*)
constexpr uint64_t kAllocator = M(0x35fa780);
using layout::kOnline;
constexpr uint64_t kRecipeTable = V300(0x398ull, 0x330ull);
constexpr uint64_t kChildren = 0x48, kState = 0xa8;
constexpr uint32_t kGridElem = 0x1fd, kDetailElem = 0x1ff;
constexpr uint16_t kGridClass = 0xe4, kDetailClass = 0xe5;
constexpr uint64_t kModel = 0x80, kCursor = 0x98;
// the key guide
constexpr uint32_t kCraftSet = 26;
constexpr uint16_t kSearchGuide = 158;           // "Search"
constexpr uint16_t kActionY = 0x97;              // an action shown with the Y icon
constexpr uint32_t kMaxLen = 20;                 // characters
constexpr uint32_t kReopenGap = 10;              // Switch port: game frames (the PC's 300 ms) without a screen frame = the screen reopened
constexpr size_t kTextCap = 96;                  // bytes of a word (20 characters of up to 4 bytes, and the NUL)
constexpr size_t kNameCap = 64;                  // bytes of a folded recipe name kept (cut beyond)
constexpr uint32_t kCache = 1600;                // recipe ids cached (the list holds at most 1500)

// "Search" / the keyboard's guide text in the game's languages (0..8: JP EN FR IT DE ES zh-Hant KO zh-Hans)
constexpr const char* kSearchWord[9] = {"検索", "Search", "Rechercher", "Cerca", "Suche", "Buscar", "搜尋", "검색", "搜索"};
constexpr const char* kGuideWord[9] = {"アイテムの名前", "Item name", "Nom de l'objet", "Nome dello strumento", "Item-Name", "Nombre del objeto",
                                       "道具名稱", "도구 이름", "道具名称"};

using guest::rd;
using guest::wr;
using guest::ok;
using guest::call;

struct NameEntry {
    char s[kNameCap];
    uint8_t len;
    uint8_t have;
};

struct State {
    uint64_t base = 0;
    bool log = true;
    std::atomic<uint32_t> tick{0};                 // game frames (game_frame)
    uint64_t screen = 0;
    uint32_t last_frame = 0;
    bool prev_down = true;
    std::atomic_flag mu = ATOMIC_FLAG_INIT;        // query (UI thread) against the key guide's label reader
    char query[kTextCap] = {};                     // as typed (the keyboard's initial text)
    char folded[kTextCap] = {};                    // case-folded; empty = no filter
    bool have_fill = false;
    uint32_t list = 0, tab = 0;                    // the last fill's list and tab
    uint32_t lang = ~0u;
    uint64_t buf = 0, opts = 0, strs = 0;          // guest blocks for the keyboard
    int client = -1;                               // the key guide client
    std::atomic<uint64_t> widget{0};               // the key guide widget that took set 26 last
    uint64_t row = 0;                              // key guide 158's table row
    uint64_t set_ids = 0;                          // set 26's six u16 ids
    std::atomic<bool> online{false};
};
State g;
NameEntry g_names[kCache];

struct Lock {
    Lock() { while (g.mu.test_and_set(std::memory_order_acquire)) {} }
    ~Lock() { g.mu.clear(std::memory_order_release); }
};

bool enabled() { return settings::get_bool(settings::Key::CraftSearch); }

size_t slen(const char* s, size_t cap) {
    size_t n = 0;
    while (n < cap && s[n]) ++n;
    return n;
}
void copy_z(char* dst, size_t cap, const char* src, size_t n) {
    n = std::min(n, cap - 1);
    std::memcpy(dst, src, n);
    dst[n] = 0;
}
bool contains(const char* hay, size_t hn, const char* nd, size_t nn) {
    if (nn == 0) return true;
    if (nn > hn) return false;
    for (size_t i = 0; i + nn <= hn; ++i)
        if (hay[i] == nd[0] && std::memcmp(hay + i, nd, nn) == 0) return true;
    return false;
}

// A data-table record (record [row + 8]; the table at +0 while the manager does not hold `off`, pkp_tables.h); 0 if none.
uint64_t table_rec(::Ctx* c, uint64_t off, uint32_t id) {
    const uint64_t row = tables::row_or_first(c, g.base, off, id);
    return row && ok(row + 8, 8) ? rd<uint64_t>(row + 8) : 0;
}

// Case folding for the match: ASCII, Latin-1 and fullwidth Latin capitals to small; markup tags (<...>) dropped. Works on whole UTF-8
// sequences, so a match never starts or ends inside a character. Switch port: into a fixed buffer (cut when full); returns the length.
size_t fold(const char* s, size_t sn, char* out, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; i < sn;) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        if (b == '<') {   // the name banks carry tags such as <fcap>
            size_t e = i;
            while (e < sn && s[e] != '>') ++e;
            if (e < sn) { i = e + 1; continue; }
        }
        size_t n = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
        if (i + n > sn) n = 1;
        if (o + n >= cap) break;
        uint32_t cp = b;
        if (n == 2) cp = (b & 0x1fu) << 6 | (s[i + 1] & 0x3fu);
        if (n == 3) cp = (b & 0x0fu) << 12 | (s[i + 1] & 0x3fu) << 6 | (s[i + 2] & 0x3fu);
        if (n == 1 && b >= 'A' && b <= 'Z') { out[o++] = static_cast<char>(b + 32); ++i; continue; }
        if (n == 2 && cp >= 0xc0 && cp <= 0xde && cp != 0xd7) {
            cp += 0x20;
            out[o++] = static_cast<char>(0xc0 | cp >> 6);
            out[o++] = static_cast<char>(0x80 | (cp & 0x3f));
            i += 2;
            continue;
        }
        if (n == 3 && cp >= 0xff21 && cp <= 0xff3a) {
            cp += 0x20;
            out[o++] = static_cast<char>(0xe0 | cp >> 12);
            out[o++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
            out[o++] = static_cast<char>(0x80 | (cp & 0x3f));
            i += 3;
            continue;
        }
        std::memcpy(out + o, s + i, n);
        o += n;
        i += n;
    }
    out[o] = 0;
    return o;
}

// Switch port: an item's name, folded, into out (no std::string: items::name allocates). Same lookup as items::name.
size_t item_folded_name(::Ctx* c, uint32_t id, char* out, size_t cap) {
    out[0] = 0;
    const uint64_t rec = id ? items::record(c, g.base, id) : 0;
    const uint16_t nid = rec && ok(rec + layout::kItemNameId, 2) ? rd<uint16_t>(rec + layout::kItemNameId) : 0;
    if (!nid || nid > layout::kNameIdMax) return 0;
    const uint64_t p = call(c, g.base + layout::kNameOf, nid, 0);
    if (!p) return 0;
    char raw[200];
    size_t n = 0;
    for (uint64_t a = p; n < sizeof raw; ++a, ++n) {
        if ((n == 0 || (a & 0xfff) == 0) && !ok(a, 1)) break;
        const char ch = rd<char>(a);
        if (!ch) break;
        raw[n] = ch;
    }
    return fold(raw, n, out, cap);
}

// The folded name of a recipe's result item, looked up once per language (cached for ids under kCache; tmp otherwise).
const char* recipe_name(::Ctx* c, uint16_t rid, char (&tmp)[kNameCap], size_t* len) {
    const uint32_t lang = language::index(g.base);
    if (lang != g.lang) { std::memset(g_names, 0, sizeof g_names); g.lang = lang; }
    NameEntry* e = rid < kCache ? &g_names[rid] : nullptr;
    if (e && e->have) { *len = e->len; return e->s; }
    const uint64_t rec = table_rec(c, kRecipeTable, rid);
    const uint16_t item = rec && ok(rec + 0x12, 2) ? rd<uint16_t>(rec + 0x12) : 0;
    const size_t n = item_folded_name(c, item, tmp, kNameCap);
    *len = n;
    if (!e) return tmp;
    std::memcpy(e->s, tmp, n + 1);
    e->len = static_cast<uint8_t>(n);
    e->have = 1;
    return e->s;
}

uint64_t child(::Ctx* c, uint64_t screen, uint32_t elem, uint16_t want) {
    volatile uint16_t cls = 0;   // Switch port: a local is a real address; the game writes it
    const uint64_t o = call(c, g.base + kChildOf, screen + kChildren, elem, reinterpret_cast<uint64_t>(&cls));
    return o && cls == want ? o : 0;
}

uint64_t galloc(::Ctx* c, uint64_t size) {
    const uint64_t a = rd<uint64_t>(g.base + kAllocator);
    if (!a) return 0;
    alignas(16) uint8_t tag[16] = {};
    const uint32_t t = 0x35;
    std::memcpy(tag, &t, sizeof t);
    return call(c, g.base + kAlloc, rd<uint64_t>(a), 3, size, 0x10, reinterpret_cast<uint64_t>(tag));
}

// The screen shows its browsing key guide (set 26 with the Search entry) now: the widget that took set 26 has taken no other set since
// and is shown (state 1 or 2).
// Switch port: Link Play no longer refuses the search (owner, 2026-12-16: QoL mods for host and visitor). It only filters the list the
// player sees. upstream game-layer refuses the visitor (kOnline); the log says when that would have happened.
bool link_play_refused(::Ctx* c) {
    static std::atomic<bool> logged{false};
    if ((call(c, g.base + kOnline, 0) & 1) && !logged.exchange(true))
        NXLOG_I(kTag, "craft search: on for a Link Play visitor too (it only filters what you see)");
    return false;
}

bool guide_up() { return key_guide::shown(g.widget.load()); }

// ---- the list ----

// In the fill, after the ids came: drop the ids whose result name does not hold the word.
void hook_fill_ids(::Ctx* c, uint64_t, void*) {
    g.list = static_cast<uint32_t>(c->x[21]) & 0xff;
    g.tab = static_cast<uint32_t>(c->x[20]) & 0xff;
    g.have_fill = true;
    if (!enabled()) return;
    char folded[kTextCap];
    {
        Lock lk;   // copied under the lock, which ask and clear_query hold while they change it
        std::memcpy(folded, g.folded, sizeof folded);
    }
    const size_t fn = slen(folded, sizeof folded);
    if (fn == 0 || g.online) return;
    const uint64_t sp = c->x[31];
    const uint64_t ids = rd<uint64_t>(sp + 8), n = rd<uint64_t>(sp + 0x10);
    if (!ids || n == 0 || n > 0x5dc || !ok(ids, n * 2)) return;
    uint64_t k = 0;
    char tmp[kNameCap];
    for (uint64_t i = 0; i < n; ++i) {
        const uint16_t id = rd<uint16_t>(ids + i * 2);
        size_t nl = 0;
        if (id == 0) continue;
        const char* nm = recipe_name(c, id, tmp, &nl);
        if (!contains(nm, nl, folded, fn)) continue;
        wr<uint16_t>(ids + k++ * 2, id);
    }
    wr<uint64_t>(sp + 0x10, k);
    if (g.log)
        NXLOG_I(kTag, "craft search: '%s' keeps %llu of %llu recipes (list %u, tab %u)", g.query, static_cast<unsigned long long>(k),
                static_cast<unsigned long long>(n), g.list, g.tab);
}

uint64_t grid_model(uint64_t grid) {
    const uint64_t args = grid ? rd<uint64_t>(grid + kModel) : 0;
    const uint64_t m = args && ok(args, 0x18) && rd<uint64_t>(args + 0x10) ? rd<uint64_t>(rd<uint64_t>(args + 8)) : 0;
    return m && ok(m, 0xa0) ? m : 0;
}
int grid_cursor(::Ctx* c, uint64_t screen) {
    const uint64_t m = grid_model(child(c, screen, kGridElem, kGridClass));
    return m ? rd<int32_t>(m + kCursor) : -1;
}

// After a new word: the front grid is filled again (through the hook above), the cells and the detail pane follow.
void refill(::Ctx* c, uint64_t screen) {
    const uint64_t grid = child(c, screen, kGridElem, kGridClass);
    if (!grid || !g.have_fill) return;
    call(c, g.base + kGridFill, grid, g.list, g.tab, 0, 0);
    call(c, g.base + kGridShow, grid);
    const uint64_t model = grid_model(grid);
    const uint64_t v = model ? rd<uint64_t>(model + 8) : 0;
    const uint64_t n = v ? rd<uint64_t>(v + 8) : 0;
    const uint16_t first = n ? rd<uint16_t>(rd<uint64_t>(v) + 4) : 0;
    if (first)
        if (const uint64_t det = child(c, screen, kDetailElem, kDetailClass)) call(c, g.base + kDetailShow, det, first);
    if (g.log)
        NXLOG_I(kTag, "craft search: list filled again, %llu entries, first recipe %u, cursor %d", static_cast<unsigned long long>(n), first,
                model ? rd<int32_t>(model + kCursor) : -1);
}

// Y: the game's keyboard (kAsk waits for the answer on the calling thread, as for a name), then the new word.
void ask(::Ctx* c, uint64_t screen) {
    if (!g.buf) {
        g.buf = galloc(c, 0x100);
        g.opts = galloc(c, 0x20);
        g.strs = galloc(c, 0x100);
    }
    if (!g.buf || !g.opts || !g.strs) {
        NXLOG_W(kTag, "craft search: no guest memory for the keyboard");
        return;
    }
    const uint32_t lang = language::index(g.base);
    std::memset(reinterpret_cast<void*>(g.buf), 0, 0x100);
    std::memcpy(reinterpret_cast<void*>(g.buf), g.query, slen(g.query, 0xff));
    std::memset(reinterpret_cast<void*>(g.opts), 0, 0x20);
    std::memset(reinterpret_cast<void*>(g.strs), 0, 0x100);
    copy_z(reinterpret_cast<char*>(g.strs), 0x40, kSearchWord[lang], slen(kSearchWord[lang], 64));   // Switch port: no snprintf
    copy_z(reinterpret_cast<char*>(g.strs + 0x40), 0x80, kGuideWord[lang], slen(kGuideWord[lang], 128));
    wr<uint64_t>(g.opts + 0x00, g.strs);
    wr<uint64_t>(g.opts + 0x10, g.strs + 0x40);
    wr<uint16_t>(g.opts + 0x18, 0);
    wr<uint16_t>(g.opts + 0x1a, static_cast<uint16_t>(kMaxLen));
    wr<uint8_t>(g.opts + 0x1d, 1);
    const int cursor_before = grid_cursor(c, screen);
    if (g.log) NXLOG_I(kTag, "craft search: asking (initial '%s')", g.query);
    const bool answered = call(c, g.base + kAsk, 6, g.buf, 0x100, g.opts) & 1;
    char word[kTextCap];
    copy_z(word, sizeof word, reinterpret_cast<const char*>(g.buf), slen(reinterpret_cast<const char*>(g.buf), 0xff));
    if (g.log)
        NXLOG_I(kTag, "craft search: keyboard %s '%s' (grid cursor %d before, %d after)", answered ? "answered" : "cancelled", word, cursor_before,
                grid_cursor(c, screen));
    // OK: the new word. Cancel: no search (the game's text check refuses an empty field, so Cancel is the way back to every recipe)
    char f[kTextCap] = {};
    size_t fl = answered ? fold(word, slen(word, sizeof word), f, sizeof f) : 0;
    while (fl && f[fl - 1] == ' ') f[--fl] = 0;
    size_t lead = 0;
    while (lead < fl && f[lead] == ' ') ++lead;
    if (lead) { for (size_t i = 0; i <= fl - lead; ++i) f[i] = f[lead + i];   // no memmove
        fl -= lead;
    }
    if (slen(f, sizeof f) == slen(g.folded, sizeof g.folded) && std::memcmp(f, g.folded, slen(f, sizeof f)) == 0) return;
    {
        Lock lk;
        if (fl) copy_z(g.query, sizeof g.query, word, slen(word, sizeof word)); else g.query[0] = 0;
        std::memcpy(g.folded, f, sizeof g.folded);
    }
    refill(c, screen);
    // the key guide shows the word: the widget takes its set again
    if (const uint64_t w = g.widget.load(); w && guide_up()) key_guide::take_set(c, w, kCraftSet);
}

void clear_query() {
    Lock lk;
    g.query[0] = 0;
    g.folded[0] = 0;
}

int hook_screen_open(::Ctx* c, uint64_t, void*) {
    const uint64_t screen = c->x[0];
    if (!screen || !ok(screen, 0x100) || rd<uint64_t>(screen) != g.base + kScreenVtable) return 0;
    if (g.log && g.folded[0]) NXLOG_I(kTag, "craft search: screen opens, search '%s' ends", g.query);
    clear_query();
    return 0;
}

// Switch port: is the Y button down? The runtime's pad state (pkp_mods.cpp), libnx HidNpadButton_Y = bit 3, held state of every
// connected pad; the press is the rising edge (hook_screen_frame).
bool y_down() { return (pkp_pad_buttons() & (uint64_t{1} << 3)) != 0; }

int hook_screen_frame(::Ctx* c, uint64_t, void*) {
    const uint64_t screen = c->x[0];
    if (!screen || !ok(screen, 0x100) || rd<uint64_t>(screen) != g.base + kScreenVtable) return 0;
    const uint32_t now = g.tick.load(std::memory_order_relaxed);
    if (screen != g.screen || now - g.last_frame > kReopenGap) {   // the screen (re)opened
        g.screen = screen;
        g.prev_down = true;   // a button still held from before does not count
    }
    g.last_frame = now;
    if (!enabled()) { g.prev_down = true; return 0; }
    g.online = link_play_refused(c);
    const bool down = y_down();
    const bool pressed = down && !g.prev_down;
    g.prev_down = down;
    if (!pressed) return 0;
    const uint8_t state = rd<uint8_t>(screen + kState);
    if (g.log) {
        const uint64_t w = g.widget.load();
        NXLOG_I(kTag, "craft search: Y, state %u, key guide widget %llx (state %d), online %d", state, static_cast<unsigned long long>(w),
                key_guide::state(w), g.online.load() ? 1 : 0);
    }
    if (g.online || state != 1 || !guide_up()) return 0;   // browsing only, with the Search prompt up
    ask(c, screen);
    return 0;
}

// ---- the key guide ----

void set_taken(::Ctx* c, uint64_t w, uint32_t set) {
    if (set != kCraftSet) {
        if (w == g.widget.load()) g.widget = 0;
        return;
    }
    g.widget = w;
    if (!g.set_ids) {
        const uint64_t ids = key_guide::set_ids(c, kCraftSet);
        g.row = key_guide::guide_row(c, kSearchGuide);
        if (!ids || !g.row) return;
        g.set_ids = ids;
    }
    // Search in the first free slot, or out of the set while online (Switch port: or while the switch is off)
    const bool online = link_play_refused(c);
    g.online = online;
    const bool want = enabled() && !online;
    int at = -1, free_slot = -1;
    for (int i = 0; i < key_guide::kSetSlots; ++i) {
        const uint16_t v = rd<uint16_t>(g.set_ids + 2 * i);
        if (v == kSearchGuide) at = i;
        if (v == 0 && free_slot < 0) free_slot = i;
    }
    if (want && at < 0 && free_slot >= 0) wr<uint16_t>(g.set_ids + 2 * free_slot, kSearchGuide);
    if (!want && at >= 0) {   // close the gap: the ids after it move up
        for (int i = at; i + 1 < key_guide::kSetSlots; ++i) wr<uint16_t>(g.set_ids + 2 * i, rd<uint16_t>(g.set_ids + 2 * (i + 1)));
        wr<uint16_t>(g.set_ids + 2 * (key_guide::kSetSlots - 1), 0);
    }
}

void part_filled(::Ctx* c, const key_guide::Part& p) {
    if (!g.row || p.row != g.row || !enabled()) return;
    const uint64_t w = g.widget.load();
    if (!w || p.widget != w) return;
    key_guide::set_icon(c, p, kActionY);
    char label[kTextCap + 64];
    label[0] = 0;
    {
        Lock lk;
        if (g.query[0]) {
            const char* sw = kSearchWord[language::index(g.base)];
            const size_t sn = slen(sw, 64), qn = slen(g.query, sizeof g.query);
            std::memcpy(label, sw, sn);
            label[sn] = ':';
            label[sn + 1] = ' ';
            std::memcpy(label + sn + 2, g.query, qn);
            label[sn + 2 + qn] = 0;
        }
    }
    if (label[0]) key_guide::set_text(c, p, label);
}

void game_frame(::Ctx*) { g.tick.fetch_add(1, std::memory_order_relaxed); }

// Switch port: always installed (hooks cannot be added later); every handler checks the switch live.
void install(const FeatureInstall& in) {
    const uint64_t base = in.base;
    g.base = base;
    in.hooks.add_entry(base + kScreenOpen, &hook_screen_open);
    in.hooks.add_entry(base + kScreenFrame, &hook_screen_frame);
    in.hooks.add_inline(base + kFillIds, &hook_fill_ids);
    g.client = key_guide::add({.name = "craft search", .set_taken = &set_taken, .part_filled = &part_filled});
    NXLOG_I(kTag, "craft search: %s (a (Y) Search key guide in the crafting screen; hooks main+0x%llx, +0x%llx, +0x%llx)",
            enabled() ? "on" : "off", static_cast<unsigned long long>(kScreenOpen), static_cast<unsigned long long>(kScreenFrame),
            static_cast<unsigned long long>(kFillIds));
}

}  // namespace

const Feature kCraftFeature = {.name = "craft", .install = &install, .game_frame = &game_frame};

}  // namespace nxrt::games::pkp
