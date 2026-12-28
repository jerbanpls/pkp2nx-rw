// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_save_now.cpp; changes marked "Switch port".
// Game layer: a Save prompt in the pause menu (#354). [pkp] save_now, on by default.
// Switch port: no quick-save key and no mouse click (PC-only); the prompt answers to a pad button (see pkp_pad_buttons).
//
// The pause menu (+) shows its actions in the game's key guide widget: A select, B close, (-) Save and Quit (the game's own, which asks
// first and then returns to the title). This module adds one more entry, "Save", which writes the save and leaves the player in the world.
// It is a key guide client (pkp_key_guide.h), the same mechanism as the title's Quit Game, the bag's Sort and the crafting screen's Search:
//   * the pause menu is known by its key guide set, not by the screen: every variant of it shows one of its own actions, Save and Quit
//     alone, Manage Connected Players / End Session / Go Back Home in a Link Play session (kPauseGuides; key guide set table dump: sets
//     33, 63, 64, 102, 108, 109, 171). The menu pointer's scan of the screen only follows the home's pause menu; over play outdoors it lets
//     go of the menu after a moment, so the prompt went away there.
//   * when a widget takes such a set, the Save guide (158, the crafting search's row; its icon and text are replaced) goes into the set's
//     first free slot, before the widget reads the set. Only pause sets get it, so it never has to be taken out again.
//   * the part is filled: the icon is the first of kButtons no other prompt of the set uses (Y, then R; no button when both are taken),
//     the text is "Save" in the game's language, and the part's layout goes to the menu pointer.
//   * a button on the prompt asks for the save. The game thread then saves the way the game's
//     own Save and Quit does: it asks the game's autosave to save now (pkp_layout.h). The autosave copies the game's state first and
//     writes the player's file, the island file and the screenshot; a visitor in Link Play writes no island file, as the game decides
//     for its autosave. A notice says when the save has been written.
#include "ui/pkp_save_now.h"
#include "ui/pkp_key_guide.h"
#include "ui/pkp_title_continue.h"
#include "core/pkp_guest.h"
#include "core/pkp_language.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"

#include <array>
#include <atomic>
#include <cstddef>

#include "nxrt/clock.h"
#include "nxrt/log.h"
#include "nxrt/notices.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "pkp";
// The key guide row the prompt borrows: the game's "Search" row (158), which the Pokedex screens (sets 5, 80 and 154) and the crafting
// search show too, on the same widget (one per player). Its icon and text are ours only in the pause menu: this client and the crafting
// one (pkp_craft.cpp) both let go of the widget when it takes another set (set_taken).
constexpr uint16_t kSaveGuide = 158;
// The pause menu's own actions (key guide ids): 90 Save & Quit, 148 End Session, 149 and 191 Go Back Home, 150 Manage Connected Players.
// A set holding one of them is the pause menu; no other set of the table holds them.
constexpr uint16_t kPauseGuides[] = {90, 148, 149, 150, 191};

// Switch port (2026-12-16): the Save prompt runs the game's own Save and Quit popup and stops before the quit. The pause menu's step
// machine (main 3.0.0, from the disassembly on the PC):
//  * 0x10d13f8 (menu, step, flag) sets the step (menu +164) and runs the new step's start (0x10d2340). The game's (-) Save and Quit is
//    action 14 of 0x10df40c, which only calls it with step 2.
//  * step 2 starts the Yes/No popup (message 0x43/158); No goes to step 1, Yes asks the autosave to save now (as save_now's request)
//    and goes to step 3, which shows "Saving..." (0x43/143). Steps 3 and 4 wait for the autosave; step 5 leaves for the title.
//  * 0x10d2030, the game's own way out of step 5 when the quit cannot start: close the popup (0xb876e8 with 0xb52398(menu + 0x30))
//    and go to step 1. A Save does exactly that instead of step 5; the autosave goes on writing in the background, as during play.
constexpr uint64_t kMenuRun = 0x10d1744;      // ldr w8, [x19, #164]: the step machine reads the step (x19 = the menu)
constexpr uint64_t kSetStep = 0x10d1410;      // mov w20, w2: in the step setter after its prologue (x0 menu, w1 step, w2 flag)
constexpr uint64_t kSetStepFn = 0x10d13f8;
constexpr uint64_t kMenuExit = 0x10d2010;     // add sp, sp, #0x360: the step machine's common exit (x19 still the menu)
constexpr uint64_t kActionAllowed = 0x10d2df8;   // (menu, action): the game's own check before its Save and Quit saves
constexpr uint64_t kPopupHandle = 0xb52398;   // (menu + 0x30)
constexpr uint64_t kPopupClose = 0xb876e8;    // (handle)
// The popup's question: step 2's start builds a message {u32 file 0x43, u16 text 158, args (data, count, capacity 6), 0x88 each} at
// sp + 0x10 and opens it with 0xb86460 (handle, message, starts on Yes, 1). For a Save the message becomes file 0, text layout::kStringText
// ("<string;0(lstr1)>", the text our key guide labels use) with one inline string argument (type 7: up to 0x80 bytes at +8), the way
// layout::kTextString (0x10349c0) builds it.
constexpr uint64_t kAskOpen = 0x10d2738;      // bl 0xb86460 in step 2's start (x1 the message, x19 the menu)
constexpr uint64_t kMsgArgs = 0x10, kMsgArgCount = 0x18, kMsgArgCap = 0x20, kArgSize = 0x88, kArgText = 0x80;
constexpr uint32_t kArgInline = 7;
// Owner (2026-12-17): the question says "save and continue", so it does not read like Save and Quit.
constexpr const char* kAskText[9] = {"セーブしてプレイを続けますか?", "Save and continue playing?", "Sauvegarder et continuer à jouer ?",
                                     "Salvare e continuare a giocare?", "Speichern und weiterspielen?", "¿Guardar y seguir jugando?",
                                     "要儲存並繼續遊玩嗎?", "저장하고 계속 플레이하시겠습니까?", "要保存并继续游玩吗?"};
constexpr uint32_t kStepIdle = 1, kStepAsk = 2, kStepSaving = 3, kStepSaved = 4, kStepQuit = 5, kActionSaveQuit = 14;


// Switch port: the PC read the pads through hid::sampled_buttons (nxrt/input_source.h). Game threads may not call libnx, so the pad
// state comes from a function the runtime may provide: bit n set = npad button n down, in libnx's HidNpadButton bit order (A 0, B 1,
// X 2, Y 3, L 6, R 7). Weak: when the runtime has none the prompt shows but no button answers it.
extern "C" uint64_t pkp_pad_buttons(void) __attribute__((weak));
constexpr uint32_t kPadY = 3, kPadR = 7;

// A prompt button: an action (input manager table) shown as that button, and the pad bit the prompt answers to.
struct Button {
    uint16_t act;
    uint8_t button;
    uint32_t pad;
    const char* name;
};
// The pause menu's set uses A, B and (-); Y and R are free there. Y first (the sort uses Y in the bag, so it is free in menus).
constexpr Button kButtons[] = {{0x97, 4, kPadY, "Y"}, {0x03, 0xb, kPadR, "R"}};

using guest::rd;
using guest::wr;

struct State {
    uint64_t base = 0;
    int client = -1;
    std::atomic<uint64_t> widget{0};    // the key guide widget that last took a pause set
    std::atomic<uint32_t> set{0};       // that pause set
    uint64_t row = 0;                   // key guide 158's table row
    std::atomic<bool> save{false};      // a Save was asked for (pad button)
    std::atomic<int> button{-1};        // the pad bit shown on the prompt, -1 = no button
    uint64_t prev_buttons = 0;          // main thread: the pads' buttons last frame
    bool logged_fill = false;
    bool logged_full = false;
    int tries = 0;                      // game frames spent waiting for the autosave to be idle and on
    int watch = 0;                      // game frames left to watch the asked-for save, 0 = none
    bool writing = false;               // the asked-for save reached the write step
    // Switch port: the prompt is the feedback (no overlay for notices): a press opens the game's own save popup (menu_run), the label
    // then says Saving... / Saved / Not saved, and presses while a save runs do nothing. (kConfirm, the old press-again step, is unused.)
    std::atomic<bool> open{false};      // the prompt's button: open the Save popup at the menu's next step
    std::atomic<uint64_t> armed{0};     // the menu whose Save and Quit popup is a Save (0 = none)
    std::atomic<bool> popup_saved{false};
    std::atomic<int64_t> travel_target{0};    // travel(): the clock offset to set when the Save and Quit starts
    std::atomic<bool> travel_wait{false};   // travel(): a Save and Quit waits for the next idle pause menu   // a Save popup's save reached the write: the frame step watches it
    uint64_t travel_menu = 0;           // the menu whose Save and Quit is a time travel, until it leaves for the title (0 = none)
    int64_t travel_back = 0;            // the clock offset from before it
    bool menu_hooks = false;            // both step machine hooks are on (else the button saves at once, as before)
    std::atomic<int> phase{0};          // Phase: the game thread sets it, the menu shows it
    int phase_frames = 0;               // game frames left in Confirm / Done / Failed
    std::atomic<int> shown_phase{-1};   // the phase whose text the prompt was last filled with
    int asked_phase = -1;               // the phase the menu last had the prompts filled for
};

enum Phase { kIdle = 0, kConfirm, kSaving, kDone, kFailed };
constexpr int kConfirmFrames = 120, kResultFrames = 90;   // game frames (4 s and 3 s at 30 fps)

// The prompt's text per phase, in the game's languages (0..8, the order of its text banks).
constexpr const char* kPhaseLabel[5][9] = {
    {"セーブ", "Save", "Sauvegarder", "Salva", "Speichern", "Guardar", "儲存", "저장", "保存"},
    {"セーブする?", "Save? Press again", "Sauvegarder ?", "Salvare?", "Speichern?", "¿Guardar?", "儲存?", "저장할까요?", "保存?"},
    {"セーブ中…", "Saving...", "Sauvegarde...", "Salvataggio...", "Speichern...", "Guardando...", "儲存中…", "저장 중…", "保存中…"},
    {"セーブしました", "Saved", "Sauvegardé", "Salvato", "Gespeichert", "Guardado", "已儲存", "저장 완료", "已保存"},
    {"セーブできません", "Not saved", "Non sauvegardé", "Non salvato", "Nicht gespeichert", "No guardado", "無法儲存", "저장 실패", "未保存"},
};

State g;

// The button of an action (input manager table, [main+0x3561718] +0xcd8), -1 if unknown.
int button_of(uint16_t act) {
    const uint64_t im = rd<uint64_t>(g.base + layout::kInputMgr);
    if (!im || !guest::ok(im + layout::kActionButtons, 16)) return -1;
    const uint64_t b = rd<uint64_t>(im + layout::kActionButtons), e = rd<uint64_t>(im + layout::kActionButtons + 8);
    if (!b || e < b || act >= (e - b) / 4 || !guest::ok(b + act * 4ull, 4)) return -1;
    return rd<uint8_t>(b + act * 4ull);
}

// The pause menu's key guide is up: the widget that took the pause set still shows it.
bool pause_shown() {
    return key_guide::shows(g.widget.load(std::memory_order_acquire), g.set.load(std::memory_order_acquire));
}

// A widget takes a set: a pause set gets the Save guide in its first free slot. The ids row and the guide's row are looked up again on every
// call: a scene change (the home) can move them. Guest thread, at the entry of the fill, so the widget reads the set with the guide in it.
void set_taken(::Ctx* c, uint64_t w, uint32_t set) {
    const uint64_t ids = key_guide::set_ids(c, set);
    if (!ids) return;
    bool pause = false;
    int at = -1, free_slot = -1;
    for (int i = 0; i < key_guide::kSetSlots; ++i) {
        const uint16_t v = rd<uint16_t>(ids + 2 * i);
        for (uint16_t p : kPauseGuides) pause |= v == p;
        if (v == kSaveGuide) at = i;
        if (v == 0 && free_slot < 0) free_slot = i;
    }
    if (!pause) {   // another screen's set on the same widget: guide 158 is that screen's own Search there
        if (w == g.widget.load(std::memory_order_acquire)) {
            g.widget.store(0, std::memory_order_release);
            static int let_go;   // game thread only
            if (let_go < 8) {
                ++let_go;
                NXLOG_I(kTag, "save now: the pause menu's key guide is let go (set %u%s)", set, at >= 0 ? ", has its own Search" : "");
            }
        }
        return;
    }
    // Online (Link Play or Cloud Islands), host and visitor alike: no Save prompt (was the visitor only, 2026-12-16).
    // Online the game saves on its own (Cloud Islands to the server); the prompt is for offline play.
    // Switched off: the same. The set is the game's table, so a prompt added before stays until it is taken out.
    const bool off = !settings::get_bool(settings::Key::SaveNow);
    if (off || (guest::call(c, g.base + layout::kIsOnline, 0) & 1)) {
        g.widget.store(0, std::memory_order_release);   // no prompt, so no button either
        if (at >= 0) {
            for (int i = at; i + 1 < key_guide::kSetSlots; ++i) wr<uint16_t>(ids + 2 * i, rd<uint16_t>(ids + 2 * (i + 1)));
            wr<uint16_t>(ids + 2 * (key_guide::kSetSlots - 1), 0);
            NXLOG_I(kTag, "save now: no Save prompt while %s (set %u, slot %d removed)", off ? "off" : "online", set, at);
        }
        return;
    }
    if (const uint64_t row = key_guide::guide_row(c, kSaveGuide); row != g.row) {
        g.row = row;
        NXLOG_I(kTag, "save now: key guide %u's table row 0x%llx (diagnostic)", kSaveGuide, static_cast<unsigned long long>(g.row));
    }
    g.set.store(set, std::memory_order_release);
    g.widget.store(w, std::memory_order_release);
    if (at >= 0) return;
    if (free_slot >= 0) {
        wr<uint16_t>(ids + 2 * free_slot, kSaveGuide);
        NXLOG_I(kTag, "save now: key guide %u added to the pause menu's set %u (slot %d)", kSaveGuide, set, free_slot);
    } else if (!g.logged_full) {
        g.logged_full = true;
        NXLOG_W(kTag, "save now: the pause menu's key guide set %u has no free slot, no Save prompt", set);
    }
}

// The Save part is filled: its button icon, its text and its layout for the menu pointer.
void part_filled(::Ctx* c, const key_guide::Part& p) {
    const uint64_t w = g.widget.load(std::memory_order_acquire);
    // Switch port, diagnostic (2026-12-16: on 3.0.0 the Save prompt showed the borrowed row's own "Search (+)"): the first parts
    // filled while a pause set is up, with what they were matched against.
    static int seen;
    if (w && seen < 12 && p.widget == w) {
        ++seen;
        NXLOG_I(kTag, "save now: part 0x%llx row 0x%llx slot %u widget 0x%llx (want row 0x%llx widget 0x%llx)",
                static_cast<unsigned long long>(p.part), static_cast<unsigned long long>(p.row), p.slot,
                static_cast<unsigned long long>(p.widget), static_cast<unsigned long long>(g.row), static_cast<unsigned long long>(w));
    } else if (w && seen < 12 && p.row == g.row) {
        ++seen;
        NXLOG_I(kTag, "save now: the Save row filled on widget 0x%llx, not the pause widget 0x%llx", static_cast<unsigned long long>(p.widget),
                static_cast<unsigned long long>(w));
    }
    if (!g.row || p.row != g.row) return;
    if (!w || p.widget != w) return;
    // The button: the first of kButtons that no other prompt of the set uses (the set is what the player sees).
    std::array<bool, 256> used{};
    key_guide::Entries e;
    if (key_guide::entries(w, &e)) {
        for (uint64_t i = 0; i < e.count; ++i) {
            const uint16_t id = e.id(i);
            if (id == kSaveGuide) continue;
            uint16_t act = 0;
            if (!key_guide::row_fields(key_guide::guide_row(c, id), &act, nullptr)) continue;
            const int b = button_of(act);
            if (b >= 0) used[b] = true;
        }
    }
    int pick = -1;
    for (int i = 0; i < static_cast<int>(std::size(kButtons)) && pick < 0; ++i)
        if (button_of(kButtons[i].act) == kButtons[i].button && !used[kButtons[i].button]) pick = i;
    g.button.store(pick >= 0 ? static_cast<int>(kButtons[pick].pad) : -1, std::memory_order_release);
    if (pick >= 0) key_guide::set_icon(c, p, kButtons[pick].act);
    const uint32_t lang = language::index(g.base);
    const int phase = g.phase.load(std::memory_order_acquire);
    key_guide::set_text(c, p, kPhaseLabel[phase][lang < 9 ? lang : 1]);
    g.shown_phase.store(phase, std::memory_order_release);   // Switch port: the label follows the phase (follow_phase)
    if (!g.logged_fill) {
        g.logged_fill = true;
        NXLOG_I(kTag, "save now: Save prompt in the pause menu (part 0x%llx, language %u, button %s)",
                static_cast<unsigned long long>(p.part), lang, pick >= 0 ? kButtons[pick].name : "none (request only)");
    }
}

void set_phase(int ph, int frames);

// Switch port: the prompt says what the save does. The phase changes on the game thread, the prompts belong to the menu's thread, so
// the menu itself has its prompts filled again (part_filled then writes the phase's text and the game makes room for it), as the
// crafting search does for its word. Once for a phase, and only from the idle menu: behind a popup the prompts are hidden.
void follow_phase(::Ctx* c, uint32_t step) {
    const int phase = g.phase.load(std::memory_order_acquire);
    if (phase == g.shown_phase.load(std::memory_order_acquire)) {
        g.asked_phase = -1;
        return;
    }
    if (step != kStepIdle || phase == g.asked_phase || !pause_shown()) return;
    g.asked_phase = phase;
    key_guide::take_set(c, g.widget.load(std::memory_order_acquire), g.set.load(std::memory_order_acquire));
}

// Switch port: the step machine is about to run a step. A press of the prompt opens the Save and Quit popup the way the game's (-)
// does (step 2), marked as a Save. Only from the idle menu (step 1) and only when the game allows its own Save and Quit here.
// Switch port (time travel, 2026-12-16): the game's own Save and Quit after its Yes, without the popup: the autosave is asked to
// save now and the menu goes to step 3, exactly as 0x10d18ac..0x10d18d4 do; steps 3, 4 and 5 then save and leave for the title.
// At the step machine's common exit (0x10d2010, step 1's own handler), so step 3 first runs on the next frame as after the game's
// Yes. (From menu_run, before the step is read, step 3 ran in the same frame, saw the autosave still idle and took step 6, the game's
// "save failed" message, although the save went on: V1, 2026-12-16.)
void menu_exit(::Ctx* c, uint64_t, void*) {
    const uint64_t m = c->x[19];
    if (!guest::ok(m + 164, 4)) return;
    const uint32_t step = rd<uint32_t>(m + 164);
    follow_phase(c, step);
    if (!g.travel_wait.load(std::memory_order_acquire)) return;
    static uint32_t logged = ~0u;   // game thread only
    if (step != logged) {
        logged = step;
        NXLOG_I(kTag, "save now: time travel waits, pause menu step %u", step);
    }
    if (step != kStepIdle || g.armed.load(std::memory_order_acquire)) return;
    const uint64_t game = rd<uint64_t>(g.base + layout::kGameState);
    if (!game) return;
    g.travel_wait.store(false, std::memory_order_release);
    logged = ~0u;
    if (!(guest::call(c, g.base + kActionAllowed, m, kActionSaveQuit) & 1)) {
        NXLOG_W(kTag, "save now: time travel dropped: the game allows no Save and Quit here (the clock is unchanged)");
        return;
    }
    {
        g.travel_back = nxrt::clock::offset();
        g.travel_menu = m;
        nxrt::clock::set_offset(g.travel_target.load(std::memory_order_acquire));
        guest::call(c, g.base + layout::kAutosaveNow, game + layout::kStateAutosaveObj, 1, 0);
        NXLOG_I(kTag, "save now: saving and going back to the title (the game's Save and Quit, no popup)");
        title_continue::arm();   // the title then continues the save by itself
        guest::call(c, g.base + kSetStepFn, m, kStepSaving, 1);
    }
}

void menu_run(::Ctx* c, uint64_t, void*) {
    const uint64_t m = c->x[19];
    if (!g.open.load(std::memory_order_acquire)) return;
    if (!guest::ok(m + 164, 4) || rd<uint32_t>(m + 164) != kStepIdle) return;   // wait for the idle menu (the press stays)
    g.open.store(false, std::memory_order_relaxed);
    if (!settings::get_bool(settings::Key::SaveNow)) return;
    if (!(guest::call(c, g.base + kActionAllowed, m, kActionSaveQuit) & 1)) {
        NXLOG_W(kTag, "save now: the game allows no Save and Quit here, so no Save either");
        notices::post("pkp.save_now", "Can't save right now", 3.0);
        set_phase(kFailed, kResultFrames);
        return;
    }
    if (settings::get_bool(settings::Key::SaveNowAtOnce)) {   // no question: the frame step asks the autosave to save (step_save)
        g.save.store(true, std::memory_order_release);
        set_phase(kSaving, 0);
        NXLOG_I(kTag, "save now: saving without the question (Save now: Saves at once)");
        return;
    }
    g.armed.store(m, std::memory_order_release);
    NXLOG_I(kTag, "save now: opening the game's save popup (menu 0x%llx)", static_cast<unsigned long long>(m));
    guest::call(c, g.base + kSetStepFn, m, kStepAsk, 1);
}

// The menu leaves a time travel's save. Step 5 is the way to the title; any other step after 3 and 4 is the game's own message that
// the save failed: the player stays in the world, so the clock goes back and the next title waits for a press.
void travel_step(uint32_t to) {
    if (to == kStepSaving || to == kStepSaved) return;
    g.travel_menu = 0;
    if (to == kStepQuit) return;
    nxrt::clock::set_offset(g.travel_back);
    title_continue::disarm();
    NXLOG_W(kTag, "save now: time travel: the game did not save (menu step %u), the clock is back at offset %lld s", to,
            static_cast<long long>(g.travel_back));
}

// Switch port: the menu changes step. While the popup is a Save: Yes and the save run as the game's; the quit (step 5) becomes the
// game's own way back to the menu (close the popup, step 1). Any other step (No, an error) ends the Save.
void set_step(::Ctx* c, uint64_t, void*) {
    const uint64_t m = c->x[0], armed = g.armed.load(std::memory_order_acquire);
    const uint32_t to = static_cast<uint32_t>(c->x[1]);
    if (m && m == g.travel_menu) travel_step(to);
    if (!armed || m != armed) return;
    if (to == kStepAsk || to == kStepSaving || to == kStepSaved) {
        NXLOG_I(kTag, "save now: save popup step %u", to);
        return;
    }
    g.armed.store(0, std::memory_order_release);
    if (to != kStepQuit) {
        NXLOG_I(kTag, "save now: save popup closed at step %u (No, or the game's own message)", to);
        return;
    }
    const uint64_t h = guest::call(c, g.base + kPopupHandle, m + 0x30);
    guest::call(c, g.base + kPopupClose, h & 0xffffffff);
    c->x[1] = kStepIdle;   // the setter goes on with step 1 instead of the quit
    g.popup_saved.store(true, std::memory_order_release);
    NXLOG_I(kTag, "save now: the save is being written, back to the pause menu instead of the title");
}

// Switch port: a Save's popup asks "Save the game?" instead of the Save and Quit question.
void ask_open(::Ctx* c, uint64_t, void*) {
    const uint64_t armed = g.armed.load(std::memory_order_acquire);
    // Switch port fix (2026-12-17): by this call the game has reused x19 (ldrh w19 at 0x10d26a4), so the menu cannot be compared here;
    // `armed` is set only when our Save prompt opened this popup and cleared when the popup ends, which is enough.
    if (!armed) return;
    c->x[2] = 1;   // a Save starts on Yes; the game's Save and Quit passes 0, which starts on No
    const uint64_t msg = c->x[1];
    if (!guest::ok(msg, kMsgArgCap + 8)) return;
    const uint64_t data = rd<uint64_t>(msg + kMsgArgs), n = rd<uint64_t>(msg + kMsgArgCount), cap = rd<uint64_t>(msg + kMsgArgCap);
    if (!data || n >= cap || !guest::ok(data + n * kArgSize, kArgSize)) {
        NXLOG_W(kTag, "save now: the popup's message has no room for the text (args %llu of %llu), the game's question stays",
                static_cast<unsigned long long>(n), static_cast<unsigned long long>(cap));
        return;
    }
    const uint32_t lang = language::index(g.base);
    const char* t = kAskText[lang < 9 ? lang : 1];
    const uint64_t arg = data + n * kArgSize;
    wr<uint32_t>(arg, kArgInline);
    size_t i = 0;
    for (; t[i] && i + 1 < kArgText; ++i) wr<char>(arg + 8 + i, t[i]);
    wr<char>(arg + 8 + i, 0);
    wr<uint64_t>(msg + kMsgArgCount, n + 1);
    wr<uint32_t>(msg, 0);
    wr<uint16_t>(msg + 8, static_cast<uint16_t>(layout::kStringText));
    NXLOG_I(kTag, "save now: the popup asks \"%s\"", t);
}

void install(const FeatureInstall& in) {
    // Switch port: the client is always added (hooks cannot be added later); the switch is read live (set_taken and game_frame).
    g.base = in.base;
    g.client = key_guide::add({.name = "save now", .set_taken = &set_taken, .part_filled = &part_filled});
    const bool a = in.hooks.add_inline(in.base + kMenuRun, &menu_run);
    const bool b = in.hooks.add_inline(in.base + kSetStep, &set_step);
    const bool d = in.hooks.add_inline(in.base + kAskOpen, &ask_open);
    const bool e = in.hooks.add_inline(in.base + kMenuExit, &menu_exit);
    if (!e) NXLOG_W(kTag, "save now: the menu's step hook FAILED (time travel cannot reload by itself, the Save prompt's text stays)");
    g.menu_hooks = a && b;
    NXLOG_I(kTag, "save now: save popup hooks %s %s, question %s", a ? "on" : "FAILED", b ? "on" : "FAILED", d ? "on" : "FAILED");
    NXLOG_I(kTag, "save now: %s at start (pause menu prompt; [pkp] save_now, read live)", settings::get_bool(settings::Key::SaveNow) ? "on" : "off");
}

// Switch port: the prompt's button (any pad) is checked on the game thread together with the autosave step; remove() is never called.
void check_button() {
    const bool up = pause_shown();
    const uint64_t buttons = up && pkp_pad_buttons ? pkp_pad_buttons() : 0;
    const int b = g.button.load(std::memory_order_acquire);
    const uint64_t mask = b >= 0 ? 1ull << b : 0;
    const bool prompt = up && mask && (buttons & mask) && !(g.prev_buttons & mask);
    if (prompt && settings::get_bool(settings::Key::SaveNow)) {
        // Switch port: a press opens the game's own Yes/No popup (menu_run); presses while a save runs do nothing.
        if (g.phase == kSaving || g.armed.load(std::memory_order_acquire)) {
        } else if (g.menu_hooks) {
            g.open.store(true, std::memory_order_release);
            NXLOG_I(kTag, "save now: button on the pause menu's Save prompt, opening the save popup");
        } else {
            g.save.store(true, std::memory_order_release);
            g.phase = kSaving;
            NXLOG_I(kTag, "save now: button on the pause menu's Save prompt (no popup hooks), saving");
        }
    }
    if (!up) g.open.store(false, std::memory_order_relaxed);   // the menu closed: the press is dropped
    g.prev_buttons = up ? buttons : ~uint64_t{0};   // a button held from before the menu opened does not count
}

void set_phase(int ph, int frames) {
    g.phase_frames = frames;
    g.phase.store(ph, std::memory_order_release);
}

// The game thread, once a frame: ask the game's autosave to save now and say when it has written the save.
void step_save(::Ctx* c) {
    const uint64_t game = rd<uint64_t>(g.base + layout::kGameState);
    // Switch port: only the autosave's own words are checked. The PC checked [game, game + 0x43c3cc): on the Switch the runtime maps
    // the game's memory lazily, so a range that long holds pages nothing has touched yet, the check failed and every Save press was
    // dropped without a word (2026-12-16, V1: 7 presses, no save).
    if (!game || !guest::ok(game + layout::kStateAutosave, layout::kStateAutosaveFlags + 4 - layout::kStateAutosave)) {
        static bool logged;
        if (g.save.load(std::memory_order_acquire) && !logged) {
            logged = true;
            NXLOG_W(kTag, "save now: the game state's autosave words are not readable (game state 0x%llx), the save waits",
                    static_cast<unsigned long long>(game));
        }
        return;
    }
    const uint32_t step = rd<uint32_t>(game + layout::kStateAutosave);
    const uint32_t flags = rd<uint32_t>(game + layout::kStateAutosaveFlags);
    if (g.watch > 0) {
        g.writing |= step == 2;
        if (step == 0 && !(flags & 4)) {   // the asked-for save has run
            g.watch = 0;
            if (g.writing) {
                notices::post("pkp.save_now", "Saved", 2.0);
                set_phase(kDone, kResultFrames);
                NXLOG_I(kTag, "save now: the game's autosave has written the save");
            } else {
                notices::post("pkp.save_now", "Not saved", 3.0);
                set_phase(kFailed, kResultFrames);
                NXLOG_W(kTag, "save now: the game's autosave stopped before writing (the game allows no save here)");
            }
        } else if (--g.watch == 0) {
            notices::post("pkp.save_now", "The game saves as soon as it can", 3.0);
            set_phase(kIdle, 0);
            NXLOG_W(kTag, "save now: the game's autosave has not started after a minute; it saves when the game allows it");
        }
    }
    if (!g.save.load(std::memory_order_acquire)) return;
    if (step != 0 || !(flags & 1)) {   // the autosave is working, or the game has it off (title, loading)
        if (g.tries == 0) NXLOG_I(kTag, "save now: waiting for the game's autosave (step %u, flags 0x%x)", step, flags);   // Switch port
        if (++g.tries > 600) {
            g.save.store(false, std::memory_order_release);
            g.tries = 0;
            notices::post("pkp.save_now", "Can't save right now", 3.0);
            set_phase(kFailed, kResultFrames);
            NXLOG_W(kTag, "save now: the game's autosave stayed busy or off, the save was not asked for");
        }
        return;
    }
    g.save.store(false, std::memory_order_release);
    g.tries = 0;
    guest::call(c, g.base + layout::kAutosaveNow, game + layout::kStateAutosaveObj, 1, 0);
    if (!(rd<uint32_t>(game + layout::kStateAutosaveFlags) & 4)) {
        NXLOG_W(kTag, "save now: the game's autosave did not take the request");
        set_phase(kFailed, kResultFrames);
        return;
    }
    g.watch = 3600;   // game frames: a minute at 60
    g.writing = false;
    notices::post("pkp.save_now", "Saving...", 30.0);
    NXLOG_I(kTag, "save now: the game's autosave was asked to save now, as its Save and Quit does");
    set_phase(kSaving, 0);
}

void game_frame(::Ctx* c) {
    if (!g.base) return;
    if (g.popup_saved.exchange(false, std::memory_order_acq_rel)) {   // Switch port: the popup's save is writing; say when it is done
        g.watch = 3600;
        g.writing = true;
        set_phase(kSaving, 0);
    }
    check_button();
    step_save(c);
    // Confirm, Done and Failed last a few seconds, then the prompt says Save again.
    if ((g.phase == kConfirm || g.phase == kDone || g.phase == kFailed) && --g.phase_frames <= 0) set_phase(kIdle, 0);
}

}  // namespace

namespace save_now {
void travel(int64_t target) {
    g.travel_target.store(target, std::memory_order_release);
    g.travel_wait.store(true, std::memory_order_release);
    NXLOG_I(kTag, "save now: time travel to offset %lld s waits for the pause menu (then saves and goes back to the title)",
            static_cast<long long>(target));
}
void cancel_travel() {
    if (g.travel_wait.exchange(false, std::memory_order_acq_rel)) NXLOG_I(kTag, "save now: the waiting time travel is cancelled");
}
bool travel_waiting(int64_t* target) {
    if (!g.travel_wait.load(std::memory_order_acquire)) return false;
    if (target) *target = g.travel_target.load(std::memory_order_acquire);
    return true;
}
}  // namespace save_now

const Feature kSaveNowFeature = {.name = "save_now", .install = &install, .game_frame = &game_frame};

}  // namespace nxrt::games::pkp
