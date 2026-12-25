#include <algorithm>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include <cctype>
#include <cstring>
#include <functional>
#include <memory>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"
#include "../save_editor/session.hpp"
#include "../save_editor/tables.hpp"
#include "../save_editor/tables_build.hpp"

using namespace brls::literals;

namespace o2n::ui
{

// ---- PokoHexNX save editor (experimental) --------------------------------
// Reads a backup, edits it in memory, and writes the edits as a NEW backup
// next to it (save_editor/session.hpp). The live save and the source
// backup are never written. The editor keeps a short log (pokohexnx.log in the
// Settings logs folder, sent only with Send Logs): the save version, the
// open-time checks as numbers, and which fields changed; never names or values.

namespace
{
const char* kNotConfirmed = "not confirmed for this game version";

// The game's text language for the names, from the console's language.
std::string nameLanguage()
{
    std::string code = "en";
#ifdef __SWITCH__
    u64 lc = 0;
    if (R_SUCCEEDED(setInitialize())) {
        if (R_SUCCEEDED(setGetSystemLanguage(&lc))) {
            char buf[9] = {};
            std::memcpy(buf, &lc, 8);
            code = buf;
        }
        setExit();
    }
#endif
    struct Map {
        const char* prefix;
        const char* lang;
    };
    static const Map map[] = { { "ja", "jp" },       { "fr", "fr" },     { "it", "it" },
                               { "de", "de" },       { "es", "es" },     { "zh-Hant", "zht" },
                               { "zh-TW", "zht" },   { "ko", "ko" },     { "zh-Hans", "zhs" },
                               { "zh-CN", "zhs" },   { "zh", "zhs" } };
    for (const Map& m : map) {
        if (code.compare(0, std::strlen(m.prefix), m.prefix) == 0) {
            return m.lang;
        }
    }
    return "en";
}

void editorLog(const std::string& line) { logLine("pokohexnx", line); }

std::string itemLine(const o2n::save::EditSession& s, int slot)
{
    // ItemSlot needs a mutable save; read the raw words through a copy-free const path.
    auto& common = const_cast<o2n::save::CommonSave&>(s.common());
    o2n::save::ItemSlot it = common.item(slot);
    if (it.empty()) {
        return "empty";
    }
    return s.names().item(it.id()) + " x" + std::to_string(it.count());
}

struct EditorState {
    std::string gameDir;
    o2n::save::NameTables names;
    std::unique_ptr<o2n::save::EditSession> session;
    bool alive = true; // false once the page is gone; work in the background may end later
    bool busy = false;
    int page = 0; // counts rebuilds, so a late correction never touches a view that was freed
};

class EditorPage : public Page
{
  public:
    EditorPage(std::string gameDir, std::string backup, std::function<void()> closed)
        : st(std::make_shared<EditorState>()), backup(std::move(backup)), closed(std::move(closed))
    {
        st->gameDir = std::move(gameDir);
        registerAction("hints/back"_i18n, brls::BUTTON_B, [this](brls::View*) {
            goBack();
            return true;
        }, false, false, brls::SOUND_BACK);
        start();
    }
    ~EditorPage() override
    {
        st->alive = false;
        brls::sync(closed);
    }

  private:
    std::shared_ptr<EditorState> st;
    brls::Label* pendingText = nullptr;
    std::string namesProblem;
    const std::string backup;
    const std::function<void()> closed;
    bool parking = false;
    bool inList = false; // a page below the first one
    int listPage = 0;
    bool partialMode = false;

    // Issue #1 (2026-12-18): with nothing to select (Preparing) borealis left the focus on a view this
    // page does not own, and its frame showed up floating in the middle of the screen. The page itself takes the
    // focus then (its frame is hidden), and before a rebuild the focus is parked on the page, so it never points
    // at a view that clearViews is about to free (the crash fixed in console_tab.cpp on 2026-12-17).
    brls::View* getDefaultFocus() override
    {
        if (!parking) {
            if (brls::View* v = Page::getDefaultFocus()) {
                return v;
            }
        }
        return this;
    }

    bool ownsFocus() const
    {
        for (brls::View* v = brls::Application::getCurrentFocus(); v; v = v->getParent()) {
            if (v == this) {
                return true;
            }
        }
        return false;
    }

    void reset(const std::string& title)
    {
        if (ownsFocus()) {
            parking = true;
            brls::Application::giveFocus(this);
            parking = false;
        }
        st->page++;
        inList = false;
        content->clearViews();
        content->addView(section(title));
    }

    // Only once the page is on screen: before that (the constructor) the focus belongs to the screen that opens it,
    // and pushActivity hands it over through getDefaultFocus.
    void focusFirst()
    {
        if (getParent()) {
            brls::Application::giveFocus(this);
        }
    }

    // Names first (built on the console the first time), then the backup.
    void start()
    {
        reset("Save editor (experimental)");
        auto* c = card();
        c->addView(note("Preparing item and Pokedex names from your game files. The first time "
                        "this can take a minute; the result is kept on your SD card."));
        content->addView(c);
        focusFirst();
        st->busy = true;
        auto state = st;
        brls::async([this, state] {
            std::string problem;
            o2n::save::NameTables names;
            try {
                std::string path = o2n::save::ensure_pack(state->gameDir, nameLanguage());
                names = o2n::save::NameTables::from_file(path);
                problem = names.problem();
            } catch (const std::exception& e) {
                problem = e.what();
            }
            brls::sync([this, state, names, problem] {
                if (!state->alive) {
                    return; // the page is closed: `this` is gone
                }
                state->names = names;
                state->busy = false;
                namesProblem = problem;
                openBackup();
            });
        });
    }

    void openBackup()
    {
        st->busy = true;
        auto state = st;
        const std::string path = backup;
        brls::async([this, state, path] {
            std::string err;
            std::unique_ptr<o2n::save::EditSession> s;
            try {
                s = o2n::save::EditSession::open(path, state->names);
            } catch (const std::exception& e) {
                err = e.what();
            }
            auto holder = std::make_shared<std::unique_ptr<o2n::save::EditSession>>(std::move(s));
            brls::sync([this, state, holder, err] {
                if (!state->alive) {
                    return;
                }
                state->busy = false;
                if (!err.empty()) {
                    editorLog("open failed: " + err);
                    reset("Backup not opened");
                    auto* c = card();
                    c->addView(note(err + " Nothing was changed. Press B to go back.", 18));
                    content->addView(c);
                    focusFirst();
                    return;
                }
                state->session = std::move(*holder);
                const auto& s = *state->session;
                editorLog(std::string("open: save version ") + s.common().layout().label + ", names " +
                          (state->names.loaded() ? state->names.tables().language : std::string("none")));
                for (const auto& c : s.checks()) {
                    editorLog(std::string("check ") + c.group + (c.ok ? " ok: " : " MISMATCH: ") + c.detail);
                }
                showEditors();
            });
        });
    }

    void refreshPending()
    {
        if (!pendingText || !st->session) {
            return;
        }
        const auto& p = st->session->pending();
        if (p.empty()) {
            pendingText->setText("No changes yet.");
            return;
        }
        std::string t;
        for (const auto& c : p) {
            t += "- " + c.what + "\n";
        }
        pendingText->setText(t);
    }

    // V1 crash, 2026-12-19: borealis's InputCell/InputNumericCell::setValue fires the cell's own callback, so a
    // callback that called setValue ran itself until memory ran out (fontstash then crashed on a failed realloc).
    // A correction now waits for the next frame, after setValue has stored the typed value, and runs with the
    // callback muted; it is dropped if the page was rebuilt or closed in between.
    void showLater(const std::shared_ptr<bool>& mute, std::function<void()> show)
    {
        auto state = st;
        int page = st->page;
        brls::sync([state, page, mute, show] {
            if (!state->alive || state->page != page) {
                return;
            }
            *mute = true;
            show();
            *mute = false;
        });
    }

    // Says so when a backup is being saved.
    bool saving() const
    {
        if (!st->session || !st->busy) {
            return false;
        }
        toast("Wait until saving is done.");
        return true;
    }

    // B: one page back. The changes are only in this page, so it asks before it closes with some.
    void goBack()
    {
        if (saving()) {
            return;
        }
        if (inList) {
            later([this] { showEditors(); });
        } else if (st->session && !st->session->pending().empty()) {
            confirm("Leave without saving? Your changes are lost.", "Leave", [this] { dismiss(); });
        } else {
            dismiss();
        }
    }

    // Runs an edit; a refusal shows its plain message.
    void edit(const std::function<void(o2n::save::EditSession&)>& fn)
    {
        if (saving()) {
            return;
        }
        try {
            fn(*st->session);
        } catch (const std::exception& e) {
            alert("Not changed", e.what());
        }
        refreshPending();
    }

  public:
    void showEditors()
    {
        auto& s = *st->session;
        const auto& common = s.common();
        std::string file = s.source().substr(s.source().rfind('/') + 1);
        reset("Editing " + file);

        auto* sum = card();
        sum->addView(text("Save version: " + std::string(common.layout().label), 18));
        std::string groups;
        for (const auto& g : s.groups()) {
            groups += std::string(g.name) + ": " + (g.available ? "can be edited" : kNotConfirmed) + "\n";
        }
        sum->addView(note(groups, 15));
        sum->addView(spaced(10.0f, note("Changes are saved as a new backup. Your game save and this backup stay as "
                                        "they are. To play with the changes, restore the new backup on the Saves "
                                        "page.")));
        if (!namesProblem.empty()) {
            sum->addView(spaced(10.0f, note("Names are not available (" + namesProblem +
                                            "). Items show as numbers; editing still works.", 15)));
        }
        sum->addView(spaced(10.0f, note("The editor writes a short log: the save version, checks as numbers and which "
                                        "fields changed, no names or values. It is only sent if you use Send Logs.",
                                        15)));
        content->addView(sum);

        content->addView(section("Player"));
        auto* pc = card();
        if (s.available("Player name")) {
            auto* name = new brls::InputCell();
            auto mute = std::make_shared<bool>(false);
            name->init("Player name", common.player_name(), [this, name, mute](std::string v) {
                if (*mute) {
                    return;
                }
                edit([&](o2n::save::EditSession& e) { e.set_player_name(v); });
                std::string now = st->session->common().player_name();
                if (now != v) { // a refused or shortened name shows what the copy holds
                    showLater(mute, [name, now] { name->setValue(now); });
                }
            }, "", "Up to 24 bytes", 24);
            pc->addView(name);
        } else {
            pc->addView(note(std::string("Player name: ") + kNotConfirmed));
        }
        if (s.available("Life Coins")) {
            auto* coins = new brls::InputNumericCell();
            auto mute = std::make_shared<bool>(false);
            coins->init("Life Coins", common.life_coins(), [this, coins, mute](long v) {
                if (*mute) {
                    return;
                }
                edit([&](o2n::save::EditSession& e) {
                    if (v < 0 || v > 0x7FFFFFFF) {
                        throw o2n::save::SaveError("Enter a number from 0 up.");
                    }
                    e.set_life_coins(int32_t(v));
                });
                long now = st->session->common().life_coins();
                if (now != v) { // a refused number shows what the copy holds
                    showLater(mute, [coins, now] { coins->setValue(now); });
                }
            }, "Life Coins", 9);
            pc->addView(coins);
        } else {
            pc->addView(note(std::string("Life Coins: ") + kNotConfirmed));
        }
        content->addView(pc);

        content->addView(section("Bag"));
        auto* bag = card();
        if (s.available("Bag")) {
            bag->addView(note("Select a slot, enter the item number (0 empties the slot), then the "
                              "count (1 to 255). Find an item's number with the search below.", 15));
            auto* search = new brls::InputCell();
            auto* found = note("", 15);
            search->init("Find an item", "", [this, found](std::string q) {
                found->setText(findItems(q));
            }, "Name or part of it", "", 32);
            bag->addView(search);
            bag->addView(found);
            for (int i = 0; i < o2n::save::kInventoryCount; i++) {
                auto* cell = new brls::DetailCell();
                cell->setText("Slot " + std::to_string(i + 1));
                cell->setDetailText(itemLine(s, i));
                cell->registerClickAction([this, i, cell](brls::View*) {
                    editSlot(i, cell);
                    return true;
                });
                bag->addView(cell);
            }
        } else {
            bag->addView(note(std::string("Bag: ") + kNotConfirmed));
        }
        content->addView(bag);

        content->addView(section("Villagers"));
        auto* vc = card();
        if (s.available("Villagers")) {
            auto list = s.villagers();
            vc->addView(note("Villagers show by number. Select one to set its friendship points (0 to " +
                             std::to_string(o2n::save::EditSession::kFriendshipMax) + ").", 15));
            auto* talks = new brls::DetailCell();
            talks->setText("Name talks: mark all done");
            talks->setDetailText(std::to_string(list.size()) + " villagers");
            talks->registerClickAction([this](brls::View*) {
                confirm("Mark every villager's name talk as done in this copy?", "Mark", [this] {
                    edit([](o2n::save::EditSession& e) { e.finish_name_talks(); });
                });
                return true;
            });
            vc->addView(talks);
            for (int i : list) {
                char label[24];
                std::snprintf(label, sizeof label, "Villager %04d", i);
                auto* cell = new brls::DetailCell();
                cell->setText(label);
                cell->setDetailText("friendship " + std::to_string(s.common().friendship(i)));
                cell->registerClickAction([this, i, cell](brls::View*) {
                    auto* ime = brls::Application::getImeManager();
                    if (!ime) {
                        return true;
                    }
                    ime->openForNumber([this, i, cell](long v) {
                        edit([&](o2n::save::EditSession& e) {
                            if (v < 0 || v > 0xFFFF) {
                                throw o2n::save::SaveError("Enter a number from 0 up.");
                            }
                            e.set_friendship(i, int(v));
                        });
                        cell->setDetailText("friendship " +
                                            std::to_string(st->session->common().friendship(i)));
                    }, "Friendship points", "0 to 170", 3);
                    return true;
                });
                vc->addView(cell);
            }
        } else {
            vc->addView(note(std::string("Villagers: ") + kNotConfirmed));
        }
        content->addView(vc);

        content->addView(section("Moves and reactions"));
        auto* ab = card();
        if (s.available("Abilities")) {
            ab->addView(note("Select a move to learn it. Surf and Glide also get the permission the "
                             "game checks.", 15));
            for (int i = 1; i < o2n::save::kSkillCount; i++) {
                if (!o2n::save::CommonSave::skill_public(i)) {
                    continue;
                }
                auto* cell = new brls::DetailCell();
                cell->setText(st->names.skill(i));
                cell->setDetailText(s.common().skill_learned(i) ? "learned" : "not learned");
                cell->registerClickAction([this, i, cell](brls::View*) {
                    if (st->session->common().skill_learned(i)) {
                        return true;
                    }
                    edit([i](o2n::save::EditSession& e) { e.learn_skill(i); });
                    cell->setDetailText(st->session->common().skill_learned(i) ? "learned" : "not learned");
                    return true;
                });
                ab->addView(cell);
            }
            auto* rc = new brls::DetailCell();
            rc->setText("Reactions: learn all");
            rc->setDetailText(s.reactions_text());
            rc->registerClickAction([this, rc](brls::View*) {
                confirm("Learn every reaction in this copy?", "Learn", [this, rc] {
                    edit([](o2n::save::EditSession& e) { e.learn_all_reactions(); });
                    rc->setDetailText(st->session->reactions_text());
                });
                return true;
            });
            ab->addView(rc);
            auto* more = new brls::DetailCell();
            more->setText("Wheels, Dive and food boosts");
            more->setDetailText("open");
            more->registerClickAction([this](brls::View*) {
                later([this] { showAbilityExtras(); });
                return true;
            });
            ab->addView(more);
        } else {
            ab->addView(note(std::string("Moves and reactions: ") + kNotConfirmed));
        }
        content->addView(ab);

        content->addView(section("Catalog"));
        auto* cat = card();
        if (s.available("Catalog") && st->names.loaded()) {
            cat->addView(note("Select a list to unlock every entry in it. Each list becomes one change "
                              "below; Discard takes it back.", 15));
            using o2n::save::CatalogueType;
            for (CatalogueType t : { CatalogueType::Pokedex, CatalogueType::Habitats,
                                     CatalogueType::Crafting, CatalogueType::Cooking }) {
                if (t == CatalogueType::Cooking && !s.available("Cooking")) {
                    cat->addView(note(std::string("Cooking: ") + kNotConfirmed, 15));
                    continue;
                }
                auto* cell = new brls::DetailCell();
                cell->setText(o2n::save::EditSession::catalogue_name(t));
                cell->setDetailText(catalogueLine(t));
                cell->registerClickAction([this, t, cell](brls::View*) {
                    std::string name = o2n::save::EditSession::catalogue_name(t);
                    confirm("Unlock every " + name + " entry in this copy?", "Unlock", [this, t, cell] {
                        edit([t](o2n::save::EditSession& e) { e.unlock_all(t); });
                        cell->setDetailText(catalogueLine(t));
                    });
                    return true;
                });
                cat->addView(cell);
                auto* pick = new brls::DetailCell();
                pick->setText(name_of(t) + ": choose single entries");
                pick->setDetailText("open");
                pick->registerClickAction([this, t](brls::View*) {
                    listPage = 0;
                    partialMode = false;
                    later([this, t] { showCatalogueList(t); });
                    return true;
                });
                cat->addView(pick);
            }
        } else if (!st->names.loaded()) {
            cat->addView(note("The catalog needs the names from your game files.", 15));
        } else {
            cat->addView(note(std::string("Catalog: ") + kNotConfirmed));
        }
        content->addView(cat);

        content->addView(section("Changes"));
        auto* ch = card();
        pendingText = note("", 16);
        ch->addView(pendingText);
        auto* buttons = row();
        buttons->setMarginTop(14);
        auto* save = button("Save as new backup", ButtonKind::Primary, [this] { askSave(); });
        save->setWidth(280);
        buttons->addView(save);
        auto* drop = button("Discard changes", ButtonKind::Plain, [this] {
            if (st->session->pending().empty()) {
                return;
            }
            confirm("Drop every change?", "Discard", [this] {
                edit([](o2n::save::EditSession& e) { e.discard(); });
                showEditors();
            });
        });
        drop->setWidth(240);
        drop->setMarginLeft(16);
        buttons->addView(drop);
        ch->addView(buttons);
        content->addView(ch);
        refreshPending();
        focusFirst();
    }

  private:
    static std::string name_of(o2n::save::CatalogueType t) { return o2n::save::EditSession::catalogue_name(t); }

    // A rebuild never runs inside the tapped row's own click: it waits for the next frame.
    void later(std::function<void()> fn)
    {
        auto state = st;
        int page = st->page;
        brls::sync([state, page, fn] {
            if (state->alive && state->page == page) {
                fn();
            }
        });
    }

    void backRow()
    {
        inList = true;
        auto* b = row();
        auto* back = button("Back", ButtonKind::Plain, [this] { later([this] { showEditors(); }); });
        back->setWidth(200);
        b->addView(back);
        content->addView(b);
    }

    // Wheel slot: a list of "empty" and the choices; picking one swaps or fills the slot.
    void wheelRow(brls::Box* box, bool reactions, int slot)
    {
        auto& s = *st->session;
        std::vector<int> ids = { 0 };
        std::vector<std::string> labels = { "empty" };
        if (reactions) {
            for (int i = 1; i < s.common().layout().reactions; i++) {
                if (s.common().reaction_public(i) && s.common().reaction_learned(i)) {
                    ids.push_back(i);
                    labels.push_back(st->names.reaction(i));
                }
            }
        } else {
            for (int i = 1; i < o2n::save::kSkillCount; i++) {
                if (o2n::save::CommonSave::skill_on_wheel(i) && s.common().skill_bit(i)) {
                    ids.push_back(i);
                    labels.push_back(st->names.skill(i));
                }
            }
        }
        int cur = reactions ? s.reaction_wheel(slot) : s.skill_wheel(slot);
        int sel = 0;
        for (size_t k = 0; k < ids.size(); k++) {
            if (ids[k] == cur) {
                sel = int(k);
            }
        }
        auto* cell = new brls::SelectorCell();
        cell->init((reactions ? "Reaction slot " : "Move slot ") + std::to_string(slot + 1), labels, sel,
                   [this, ids, reactions, slot](int c) {
                       if (c < 0 || c >= int(ids.size())) {
                           return;
                       }
                       edit([&](o2n::save::EditSession& e) {
                           if (reactions) {
                               e.set_reaction_wheel(slot, ids[size_t(c)]);
                           } else {
                               e.set_skill_wheel(slot, ids[size_t(c)]);
                           }
                       });
                       later([this] { showAbilityExtras(); }); // a swap changes another slot too
                   });
        box->addView(cell);
    }

    void unlockRow(brls::Box* box, const std::string& title, bool done, const std::string& hint,
                   std::function<void(o2n::save::EditSession&)> act)
    {
        auto* cell = new brls::DetailCell();
        cell->setText(title);
        cell->setDetailText(done ? "unlocked" : hint);
        cell->registerClickAction([this, title, done, act](brls::View*) {
            if (done) {
                return true;
            }
            confirm("Unlock " + title + " in this copy?", "Unlock", [this, act] {
                edit(act);
                later([this] { showAbilityExtras(); });
            });
            return true;
        });
        box->addView(cell);
    }

  public:
    void showAbilityExtras()
    {
        auto& s = *st->session;
        reset("Moves, wheels and boosts");
        backRow();
        auto* mv = card();
        mv->addView(note("Learn one move. Surf and Glide also get the permission the game checks. A newly "
                         "learned move takes the first empty wheel slot.", 15));
        for (int i = 1; i < o2n::save::kSkillCount; i++) {
            if (!o2n::save::CommonSave::skill_public(i)) {
                continue;
            }
            auto* cell = new brls::DetailCell();
            cell->setText(st->names.skill(i));
            cell->setDetailText(s.common().skill_learned(i) ? "learned" : "not learned");
            cell->registerClickAction([this, i](brls::View*) {
                if (st->session->common().skill_learned(i)) {
                    return true;
                }
                edit([i](o2n::save::EditSession& e) { e.learn_skill(i); });
                later([this] { showAbilityExtras(); });
                return true;
            });
            mv->addView(cell);
        }
        content->addView(section("Moves"));
        content->addView(mv);

        content->addView(section("Move wheel"));
        auto* mw = card();
        mw->addView(note("Pick which learned move sits in each slot. Choosing a move that is already on "
                         "the wheel swaps the two slots.", 15));
        for (int i = 0; i < o2n::save::EditSession::kSkillWheelSlots; i++) {
            wheelRow(mw, false, i);
        }
        content->addView(mw);

        content->addView(section("Reaction wheel"));
        auto* rw = card();
        rw->addView(note("Learn reactions first (Reactions: learn all), then place them here.", 15));
        for (int i = 0; i < o2n::save::EditSession::kReactionWheelSlots; i++) {
            wheelRow(rw, true, i);
        }
        content->addView(rw);

        content->addView(section("Dive, absorption and food boosts"));
        auto* ub = card();
        ub->addView(note("Each one needs its move to be learned first. A locked row that cannot be "
                         "unlocked yet says so.", 15));
        const auto& c = s.common();
        unlockRow(ub, "Dive", s.dive_unlocked(),
                  c.skill_learned(10) ? "locked" : "needs " + st->names.skill(10),
                  [](o2n::save::EditSession& e) { e.unlock_dive(); });
        unlockRow(ub, "Liquid absorption", s.liquid_absorption_unlocked(),
                  c.skill_bit(3) ? "locked" : "needs " + st->names.skill(3),
                  [](o2n::save::EditSession& e) { e.unlock_liquid_absorption(); });
        for (int i = 1; i < o2n::save::kSkillCount; i++) {
            if (!o2n::save::CommonSave::has_food_boost(i)) {
                continue;
            }
            bool can = s.can_unlock_food_boost(i);
            unlockRow(ub, "Food boost: " + st->names.skill(i), s.food_boost_unlocked(i),
                      can ? "locked" : (c.skill_learned(i) ? "needs Dive" : "needs the move"),
                      [i](o2n::save::EditSession& e) { e.unlock_food_boost(i); });
        }
        content->addView(ub);
        content->addView(section("Changes"));
        auto* ch = card();
        pendingText = note("", 16);
        ch->addView(pendingText);
        content->addView(ch);
        backRow();
        refreshPending();
        focusFirst();
    }

    void showCatalogueList(o2n::save::CatalogueType t)
    {
        using o2n::save::CatalogueType;
        auto& s = *st->session;
        reset(name_of(t) + ": single entries");
        backRow();
        auto ids = s.catalogue_entries(t);
        const int per = 40;
        int pages = std::max(1, int((ids.size() + per - 1) / per));
        listPage = std::min(std::max(listPage, 0), pages - 1);
        auto* info = card();
        info->addView(note("Select an entry to unlock it. Names come from your game files. There is no way "
                           "to lock one entry again; \"Take back last unlock\" undoes the latest unlock, "
                           "one step at a time, and Discard (on the main screen) drops all changes.", 15));
        bool canPartial = t == CatalogueType::Pokedex || t == CatalogueType::Habitats;
        if (canPartial) {
            auto* mode = new brls::DetailCell();
            mode->setText("Next tap");
            mode->setDetailText(partialMode ? (t == CatalogueType::Pokedex ? "marks it seen" : "marks it found")
                                            : "unlocks it fully");
            mode->registerClickAction([this, t](brls::View*) {
                partialMode = !partialMode;
                later([this, t] { showCatalogueList(t); });
                return true;
            });
            info->addView(mode);
        }
        auto* undo = new brls::DetailCell();
        undo->setText("Take back last unlock");
        undo->setDetailText(s.can_undo_unlock() ? "available" : "nothing to take back");
        undo->registerClickAction([this, t](brls::View*) {
            if (!st->session->can_undo_unlock()) {
                return true;
            }
            edit([](o2n::save::EditSession& e) { e.undo_unlock(); });
            later([this, t] { showCatalogueList(t); });
            return true;
        });
        info->addView(undo);
        content->addView(info);

        auto* list = spaced(14.0f, card());
        size_t from = size_t(listPage) * per, to = std::min(ids.size(), from + per);
        for (size_t k = from; k < to; k++) {
            int id = ids[k];
            auto* cell = new brls::DetailCell();
            cell->setText(s.entry_name(t, id));
            cell->setDetailText(s.entry_state(t, id));
            cell->registerClickAction([this, t, id, cell](brls::View*) {
                bool part = partialMode && (t == CatalogueType::Pokedex || t == CatalogueType::Habitats);
                if (!st->session->can_unlock_entry(t, id, part)) {
                    toast("Already at this step.");
                    return true;
                }
                edit([&](o2n::save::EditSession& e) { e.unlock_entry(t, id, part); });
                cell->setDetailText(st->session->entry_state(t, id));
                return true;
            });
            list->addView(cell);
        }
        if (ids.empty()) {
            list->addView(note("No entries are listed for this save.", 15));
        }
        content->addView(list);
        auto* nav = spaced(14.0f, row());
        nav->addView(text("Page " + std::to_string(listPage + 1) + " of " + std::to_string(pages), 18));
        if (listPage > 0) {
            auto* prev = button("Previous", ButtonKind::Plain, [this, t] {
                listPage--;
                later([this, t] { showCatalogueList(t); });
            });
            prev->setWidth(200);
            prev->setMarginLeft(16);
            nav->addView(prev);
        }
        if (listPage + 1 < pages) {
            auto* next = button("Next", ButtonKind::Plain, [this, t] {
                listPage++;
                later([this, t] { showCatalogueList(t); });
            });
            next->setWidth(200);
            next->setMarginLeft(16);
            nav->addView(next);
        }
        content->addView(nav);
        content->addView(section("Changes"));
        auto* ch = card();
        pendingText = note("", 16);
        ch->addView(pendingText);
        content->addView(ch);
        backRow();
        refreshPending();
        focusFirst();
    }

  private:
    std::string catalogueLine(o2n::save::CatalogueType t) const
    {
        o2n::save::CatalogueCount n = st->session->catalogue(t);
        std::string done = t == o2n::save::CatalogueType::Pokedex    ? " registered"
                           : t == o2n::save::CatalogueType::Habitats ? " complete"
                           : t == o2n::save::CatalogueType::Crafting ? " learned"
                                                                     : " cooked";
        return std::to_string(n.full) + " of " + std::to_string(n.total) + done;
    }

    std::string findItems(const std::string& q) const
    {
        const auto& items = st->names.tables().items;
        if (q.empty() || items.empty()) {
            return items.empty() ? "Names are not available: enter item numbers." : "";
        }
        std::string lq;
        for (char ch : q) {
            lq += char(std::tolower(static_cast<unsigned char>(ch)));
        }
        std::string out;
        int n = 0;
        for (size_t i = 1; i < items.size() && n < 12; i++) {
            std::string li;
            for (char ch : items[i]) {
                li += char(std::tolower(static_cast<unsigned char>(ch)));
            }
            if (!items[i].empty() && li.find(lq) != std::string::npos) {
                out += std::to_string(i) + "  " + items[i] + "\n";
                n++;
            }
        }
        return n ? out : "No item matches.";
    }

    void editSlot(int slot, brls::DetailCell* cell)
    {
        auto* ime = brls::Application::getImeManager();
        if (!ime) {
            return;
        }
        ime->openForNumber([this, slot, cell](long id) {
            if (id <= 0) {
                edit([&](o2n::save::EditSession& e) { e.set_item(slot, 0, 0); });
                cell->setDetailText(itemLine(*st->session, slot));
                return;
            }
            bool known = false;
            edit([&](o2n::save::EditSession& e) {
                e.need_item(slot, id);
                known = true;
            });
            if (!known) {
                return;
            }
            auto* ime2 = brls::Application::getImeManager();
            ime2->openForNumber([this, slot, cell, id](long count) {
                edit([&](o2n::save::EditSession& e) {
                    if (count < 1 || count > 255) {
                        throw o2n::save::SaveError("Enter a count from 1 to 255.");
                    }
                    e.set_item(slot, uint16_t(id), int(count));
                });
                cell->setDetailText(itemLine(*st->session, slot));
            }, "Count for " + st->names.item(int(id)), "1 to 255", 3);
        }, "Item number for slot " + std::to_string(slot + 1), "0 empties the slot", 4);
    }

    void askSave()
    {
        auto& s = *st->session;
        if (s.pending().empty()) {
            toast("No changes to save.");
            return;
        }
        std::string dest;
        try {
            dest = s.next_copy();
        } catch (const std::exception& e) {
            alert("Not saved", e.what());
            return;
        }
        std::string msg = "Save these changes as a new backup?\n\n";
        for (const auto& c : s.pending()) {
            msg += "- " + c.what + "\n";
        }
        msg += "\nNew file: " + dest.substr(dest.rfind('/') + 1) +
               "\nYour game save and the chosen backup stay as they are.";
        confirm(msg, "Save", [this] { doSave(); });
    }

    void doSave()
    {
        if (st->busy) {
            return;
        }
        st->busy = true;
        toast("Saving...");
        auto state = st;
        std::string keys;
        for (const auto& c : st->session->pending()) {
            keys += (keys.empty() ? "" : ", ") + c.key;
        }
        editorLog("save: " + std::to_string(st->session->pending().size()) + " changes (" + keys + ")");
        brls::async([this, state] {
            std::string path, err;
            try {
                path = state->session->save_copy();
            } catch (const std::exception& e) {
                err = e.what();
            }
            brls::sync([this, state, path, err] {
                if (!state->alive) {
                    return;
                }
                state->busy = false;
                refreshPending();
                editorLog(err.empty() ? "saved a new backup" : "save failed: " + err);
                if (err.empty()) {
                    alert("Saved", "New backup: " + path.substr(path.rfind('/') + 1) +
                                       "\n\nRestore it on the Saves page to play with the changes. Keep "
                                       "the original backup until you have checked the game.");
                } else {
                    alert("Not saved", err);
                }
            });
        });
    }
};

} // namespace

void openSaveEditor(const std::string& gameDir, const std::string& backup, std::function<void()> closed)
{
    auto* page = new EditorPage(gameDir, backup, std::move(closed));
    auto frame = new brls::AppletFrame(page);
    frame->setTitle("PokoHexNX save editor (experimental)");
    brls::Application::pushActivity(new brls::Activity(frame));
}

} // namespace o2n::ui
