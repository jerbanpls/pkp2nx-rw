// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include "o2n/config.h"
#include "o2n/dump.h"
#include "o2n/log.h"
#include "o2n/lsfg_status.h"
#include "o2n/npdm.h"
#include "o2n/romfs_io.h"
#include "o2n/settings_model.h"
#include "o2n/util.h"
}

namespace o2n::ui
{
namespace
{

constexpr uint32_t kCoreValues[] = {0, 2, 1};

int coreToIndex(uint32_t value)
{
    for (int i = 0; i < 3; ++i)
    {
        if (kCoreValues[i] == value)
            return i;
    }
    return 0;
}

std::string capitalizeFirst(const char* raw)
{
    if (!raw || raw[0] == '\0')
        return {};
    std::string out(raw);
    if (out[0] >= 'a' && out[0] <= 'z')
        out[0] = static_cast<char>(out[0] - ('a' - 'A'));
    return out;
}

std::string formatYyyymmdd(uint32_t ymd)
{
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u", ymd / 10000u, (ymd / 100u) % 100u, ymd % 100u);
    return buf;
}

std::string buildLsfgStatus(const Game& game, bool frameGenOn)
{
    o2n_lsfg_status_t st{};
    std::string chosenDir = game.logDir();
    std::string ownFile   = chosenDir + "/" + O2N_LSFG_STATUS_FILE;
    if (!o2n_lsfg_status_read(ownFile.c_str(), &st))
    {
        std::string sharedDir  = logDir();
        std::string sharedFile = sharedDir + "/" + O2N_LSFG_STATUS_FILE;
        if (o2n_lsfg_status_read(sharedFile.c_str(), &st))
            chosenDir = sharedDir;
    }

    std::string summary = readText(chosenDir + "/last-summary.txt", 600);
    char build[24]      = {};
    char attempt[24]    = {};
    o2n_lsfg_run_ids(summary.c_str(), build, sizeof(build), attempt, sizeof(attempt));

    char cacheKey[40] = {};
    o2n_lsfg_cache_key(O2N_LSFG_CACHE_DIR, cacheKey, sizeof(cacheKey));

    char line[256] = {};
    o2n_lsfg_status_format(&st, build, attempt, cacheKey, frameGenOn, line, sizeof(line));
    return line;
}

std::vector<uint8_t> readBinaryPrefix(const std::string& path, size_t maxBytes)
{
    std::vector<uint8_t> data;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return data;
    data.resize(maxBytes);
    size_t got = std::fread(data.data(), 1, maxBytes, f);
    std::fclose(f);
    data.resize(got);
    return data;
}

// The game's mods.ini has "testing = on" (Pokopia's Testing features
// switch; other games have no such line). Same reading as the mod's
// settings::file_bool: on, true or 1; the last line wins.
bool testingOn(const std::string& dir)
{
    FILE* f = fopen((dir + "/mods.ini").c_str(), "r");
    if (!f) {
        return false;
    }
    bool on = false;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        const char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "testing", 7) != 0) continue;
        p += 7;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        on = !strncmp(p, "on", 2) || !strncmp(p, "true", 4) || *p == '1';
    }
    fclose(f);
    return on;
}

// The language pack folder as the runtime will take it at the next start
// (src/runtime/romfs_boot.c, docs/language-packs.md): its files that the
// game has, or why it is not used.
std::string langpackLine(std::string dir, const std::string& romfs)
{
    struct stat st{};
    if (stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        return "Language pack: none";
    }
    std::string sub = dir + "/romfs";
    if (stat(sub.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        dir = sub;
    }
    int used = 0;
    std::string refused;
    std::vector<std::string> todo{""};
    while (!todo.empty() && refused.empty()) {
        std::string rel = todo.back();
        todo.pop_back();
        DIR* d = opendir((dir + (rel.empty() ? "" : "/" + rel)).c_str());
        if (!d) {
            continue;
        }
        while (dirent* e = readdir(d)) {
            std::string name = e->d_name;
            if (name == "." || name == "..") {
                continue;
            }
            std::string r = rel.empty() ? name : rel + "/" + name;
            struct stat ps{}, gs{};
            if (stat((dir + "/" + r).c_str(), &ps) != 0) {
                continue;
            }
            if (S_ISDIR(ps.st_mode)) {
                todo.push_back(r);
                continue;
            }
            if (romfs.empty() || stat((romfs + "/" + r).c_str(), &gs) != 0) {
                continue; // a file the game does not have is not added
            }
            size_t n = name.size();
            bool idx = n >= 4 && name[n - 4] == '.' && (name[n - 3] | 0x20) == 'i' &&
                       (name[n - 2] | 0x20) == 'd' && (name[n - 1] | 0x20) == 'x';
            if (ps.st_size <= 0) {
                refused = r + " is empty";
            } else if (idx && ps.st_size != gs.st_size) {
                refused = "made for another game version (" + r + ")";
            } else {
                used++;
            }
        }
        closedir(d);
    }
    if (!refused.empty()) {
        return "Language pack: not used, " + refused;
    }
    if (used > 64) { // LANGPACK_MAX in src/runtime/romfs_boot.c
        return "Language pack: not used, more than 64 files";
    }
    if (used == 0) {
        return "Language pack: not used, it has no file the game has (copy the contents of "
               "the pack's romfs folder into " + std::string(O2N_LANGPACK_DIR) + ")";
    }
    return "Language pack: " + std::to_string(used) +
           " files replace the game's at the next start (community pack, not tested by "
           "PKP2NX)";
}

std::string buildDetailsText(const Game& game)
{
    std::string out = "Folder: " + game.folder;
    O2nDump dump{};
    char err[160] = {};
    if (o2n_dump_discover(game.dir().c_str(), &dump, err, sizeof(err)) != 0)
    {
        out += "\nGame files: ";
        out += err;
        return out;
    }

    char line[200];
    std::snprintf(line, sizeof(line), "\nExeFS version %u, RomFS %s", dump.exefs_version,
                  dump.romfs[0] ? "found" : "missing");
    out += line;

    out += "\nModules:";
    for (uint32_t i = 0; i < dump.module_count; ++i)
    {
        out += ' ';
        out += dump.modules[i];
    }

    const std::string pack =
        "\n" + langpackLine(game.dir() + "/" + O2N_LANGPACK_DIR, dump.romfs);
    std::string npdmPath = std::string(dump.exefs) + "/main.npdm";
    auto bytes           = readBinaryPrefix(npdmPath, 0x4000);
    if (bytes.empty())
    {
        out += "\nmain.npdm: cannot read" + pack;
        return out;
    }

    O2nNpdm npdm{};
    char npdmErr[160] = {};
    if (o2n_npdm_parse(bytes.data(), bytes.size(), &npdm, npdmErr, sizeof(npdmErr)) != 0)
    {
        out += "\nmain.npdm: ";
        out += npdmErr;
        out += pack;
        return out;
    }

    std::snprintf(line, sizeof(line),
                  "\nMade for %s. Main thread: priority %u, core %u, stack 0x%x",
                  npdm.switch2 ? "Switch 2" : "Switch 1", npdm.main_priority, npdm.main_core,
                  npdm.main_stack_size);
    out += line;
    out += pack;
    return out;
}

class GameTab : public Page
{
  public:
    explicit GameTab(int index)
        : gameIndex(index), alive(std::make_shared<bool>(true))
    {
        Game& game   = games()[gameIndex];
        settingsPath = game.settingsPath();
        infoPtr      = game.info.get();
        loadedInfo   = game.hasInfo ? infoPtr : nullptr;

        o2n_config_load(&cfg, settingsPath.c_str());
        if (game.hasInfo)
        {
            o2n_config_game_defaults(&cfg, infoPtr);
            o2n_config_prune_options(&cfg, infoPtr);
            optionCount = o2n_option_rows(infoPtr, optionRows, O2N_OPTION_MAX);
        }

        buildHero(game);
        if (runningGame() == gameIndex)
            buildRunningBanner();
        buildGraphics(game);
        buildGameOptions();
        buildMemoryAndCpu();
        buildEvents();
        buildExtras();
        buildExperimental(game);
        buildTroubleshooting();
        buildReset(game);
        buildDetails(game);
        if (runningGame() != gameIndex)
        {
            content->addView(section("Remove"));
            content->addView(removeCard(gameIndex));
        }

        refreshAll();
    }

    ~GameTab() override
    {
        *alive = false;
    }

  private:
    int gameIndex = 0;
    std::shared_ptr<bool> alive;
    std::string settingsPath;
    O2nConfig cfg{};
    const O2nGameInfo* infoPtr    = nullptr;
    const O2nGameInfo* loadedInfo = nullptr;
    O2nOptionRow optionRows[O2N_OPTION_MAX]{};
    uint32_t optionCount = 0;
    std::deque<Setting> settings;

    void refreshAll()
    {
        for (auto& s : settings)
        {
            if (s.refresh)
                s.refresh();
        }
    }

    void saveAndRefresh()
    {
        if (!o2n_config_save(&cfg, settingsPath.c_str()))
            alert("Couldn't save", "Could not write " + settingsPath + ".");
        refreshAll();
    }

    void addBoolRow(const std::string& title, bool* field, const std::string& noteText)
    {
        Setting& s = settings.emplace_back();
        auto* cell = new brls::BooleanCell();
        cell->init(title, *field, [this, field](bool on) {
            *field = on;
            saveAndRefresh();
        });
        s.cell = cell;
        addSetting(content, s);
        s.refresh = [cell, field, &s, noteText]() {
            cell->setOn(*field, false);
            setNote(s, noteText);
        };
    }

    void addOptionRow(const O2nOptionRow& row)
    {
        char titleBuf[96] = {};
        o2n_option_row_title(infoPtr, &row, titleBuf, sizeof(titleBuf));
        Setting& s = settings.emplace_back();

        if (!row.group)
        {
            auto* cell = new brls::BooleanCell();
            bool cur   = o2n_option_row_choice(infoPtr, &cfg, &row) != 0;
            cell->init(titleBuf, cur, [this, &row](bool on) {
                if (!o2n_option_row_set(infoPtr, &cfg, &row, on ? 1 : 0))
                {
                    alert("Too many options",
                          "settings.ini holds at most " + std::to_string(O2N_OPTION_MAX) +
                              " option choices.");
                }
                saveAndRefresh();
            });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [this, cell, &row, &s]() {
                cell->setOn(o2n_option_row_choice(infoPtr, &cfg, &row) != 0, false);
                char noteBuf[256] = {};
                o2n_option_row_note(infoPtr, &cfg, &row, noteBuf, sizeof(noteBuf));
                setNote(s, noteBuf);
            };
            return;
        }

        auto collectChoices = [this, &row]() {
            std::vector<std::string> items;
            uint32_t n = o2n_option_row_choices(&row);
            items.reserve(n);
            for (uint32_t c = 0; c < n; ++c)
            {
                char valBuf[64] = {};
                o2n_option_row_value(infoPtr, &cfg, &row, static_cast<int>(c), valBuf,
                                     sizeof(valBuf));
                items.emplace_back(valBuf);
            }
            return items;
        };

        auto* cell = new brls::SelectorCell();
        cell->init(titleBuf, collectChoices(), o2n_option_row_choice(infoPtr, &cfg, &row),
                   [this, &row](int chosen) {
                       if (!o2n_option_row_set(infoPtr, &cfg, &row, chosen))
                       {
                           alert("Too many options",
                                 "settings.ini holds at most " + std::to_string(O2N_OPTION_MAX) +
                                     " option choices.");
                       }
                       saveAndRefresh();
                   });
        s.cell = cell;
        addSetting(content, s);
        s.refresh = [this, cell, collectChoices, &row, &s]() {
            cell->setData(collectChoices());
            cell->setSelection(o2n_option_row_choice(infoPtr, &cfg, &row), true);
            char noteBuf[256] = {};
            o2n_option_row_note(infoPtr, &cfg, &row, noteBuf, sizeof(noteBuf));
            setNote(s, noteBuf);
        };
    }

    void buildHero(const Game& game)
    {
        auto* c      = card();
        auto* header = row();
        header->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

        auto* nameLbl = text(game.displayName(), 28);
        nameLbl->setSingleLine(true);
        nameLbl->setShrink(1.0f);
        header->addView(nameLbl);

        brls::Box* statusPill = nullptr;
        if (!game.hasInfo)
            statusPill = pill("Not set up", color::bad());
        else if (runningGame() == gameIndex)
            statusPill = pill("Running", color::warn());
        else
            statusPill = pill("Installed", color::good());
        statusPill->setShrink(0.0f);
        statusPill->setMarginLeft(16);
        header->addView(statusPill);
        c->addView(header);

        std::string idLine = game.hasInfo
                                 ? "Title ID " + hex16(game.info->title_id)
                                 : "game.ini missing. Upload again with sdftp.py push-game";
        auto* idLbl = note(idLine, 17);
        idLbl->setMarginTop(4);
        c->addView(idLbl);

        auto* sizeLbl = note("On the SD card: counting...", 17);
        sizeLbl->setMarginTop(4);
        c->addView(sizeLbl);
        content->addView(c);

        std::shared_ptr<bool> guard = alive;
        std::string dir             = game.dir();
        brls::async([guard, dir, sizeLbl]() {
            uint64_t bytes = folderBytes(dir);
            brls::sync([guard, sizeLbl, bytes]() {
                if (!*guard)
                    return;
                sizeLbl->setText("On the SD card: " + sizeText(bytes) +
                                 " (the HOME menu shows only the installed title)");
            });
        });
    }

    void buildRunningBanner()
    {
        auto* c = card();
        c->setMarginTop(16);
        c->setBorderColor(color::warn());
        c->addView(text("Running", 20, color::warn()));
        auto* n = note("Close the game from the HOME menu to apply changes.");
        n->setMarginTop(4);
        c->addView(n);
        content->addView(c);
    }

    void buildGraphics(const Game& game)
    {
        content->addView(section("Graphics"));
        bool sized = game.hasInfo && o2n_graphics_rows(infoPtr);

        O2nSize sizes[O2N_RENDER_SIZE_MAX]{};
        uint32_t sizeCount = sized ? o2n_render_sizes(infoPtr, sizes, O2N_RENDER_SIZE_MAX) : 0;

        if (sized)
        {
            std::vector<std::string> choices;
            choices.reserve(sizeCount);
            for (uint32_t i = 0; i < sizeCount; ++i)
            {
                char buf[16] = {};
                o2n_size_text(infoPtr, i, buf, sizeof(buf));
                choices.emplace_back(buf);
            }
            Setting& s = settings.emplace_back();
            auto* cell = new brls::SelectorCell();
            cell->init("Render resolution", choices,
                       static_cast<int>(o2n_render_choice(infoPtr, &cfg)), [this](int chosen) {
                           o2n_render_set(infoPtr, &cfg, static_cast<uint32_t>(chosen));
                           saveAndRefresh();
                       });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [this, cell, &s]() {
                cell->setSelection(static_cast<int>(o2n_render_choice(infoPtr, &cfg)), true);
                cell->setDetailTextColor(color::accent());
                char noteBuf[256] = {};
                o2n_render_note(infoPtr, &cfg, noteBuf, sizeof(noteBuf));
                setNote(s, noteBuf, color::secondary());
            };
        }

        if (sized)
        {
            std::vector<std::string> choices;
            uint32_t n = o2n_upscale_choices(infoPtr);
            choices.reserve(n);
            for (uint32_t i = 0; i < n; ++i)
            {
                char buf[64] = {};
                o2n_upscale_value(infoPtr, i, buf, sizeof(buf));
                choices.emplace_back(buf);
            }
            Setting& s = settings.emplace_back();
            auto* cell = new brls::SelectorCell();
            cell->init("Upscaling", choices, static_cast<int>(o2n_upscale_choice(infoPtr, &cfg)),
                       [this](int chosen) {
                           o2n_upscale_set(infoPtr, &cfg, static_cast<uint32_t>(chosen));
                           saveAndRefresh();
                       });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [this, cell, &s]() {
                cell->setSelection(static_cast<int>(o2n_upscale_choice(infoPtr, &cfg)), true);
                bool inactive = o2n_upscale_inactive(infoPtr, &cfg);
                cell->setDetailTextColor(inactive ? color::warn() : color::accent());
                char noteBuf[256] = {};
                o2n_upscale_note(infoPtr, &cfg, noteBuf, sizeof(noteBuf));
                setNote(s, noteBuf, inactive ? color::warn() : color::secondary());
            };
        }

        {
            std::vector<std::string> choices;
            uint32_t n = o2n_fps_choice_count(loadedInfo);
            choices.reserve(n);
            for (uint32_t i = 0; i < n; ++i)
            {
                uint32_t f = o2n_fps_choice_value(loadedInfo, i);
                choices.push_back(f == 0 ? "Off" : std::to_string(f) + " fps");
            }
            Setting& s = settings.emplace_back();
            auto* cell = new brls::SelectorCell();
            cell->init("FPS limit", choices,
                       static_cast<int>(o2n_fps_choice_index(loadedInfo, cfg.fps_limit)),
                       [this](int chosen) {
                           cfg.fps_limit =
                               o2n_fps_choice_value(loadedInfo, static_cast<uint32_t>(chosen));
                           saveAndRefresh();
                       });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [this, cell, &s]() {
                cell->setSelection(
                    static_cast<int>(o2n_fps_choice_index(loadedInfo, cfg.fps_limit)), true);
                const char* nt = o2n_fps_note(loadedInfo, &cfg);
                setNote(s, nt ? nt : "", color::secondary());
            };
        }

        if (sized && o2n_dynamic_rows(infoPtr))
        {
            {
                Setting& s = settings.emplace_back();
                auto* cell = new brls::BooleanCell();
                cell->init("Dynamic resolution", cfg.dynamic, [this](bool on) {
                    cfg.dynamic = on;
                    saveAndRefresh();
                });
                s.cell = cell;
                addSetting(content, s);
                s.refresh = [this, cell, &s]() {
                    cell->setOn(cfg.dynamic, false);
                    bool inactive     = o2n_dynamic_inactive(infoPtr, &cfg);
                    char noteBuf[256] = {};
                    o2n_dynamic_note(infoPtr, &cfg, noteBuf, sizeof(noteBuf));
                    setNote(s, noteBuf, inactive ? color::warn() : color::secondary());
                };
            }
            {
                std::vector<std::string> choices;
                for (uint32_t i = 1; i < sizeCount; ++i)
                {
                    char buf[16] = {};
                    o2n_size_text(infoPtr, i, buf, sizeof(buf));
                    choices.emplace_back(buf);
                }
                Setting& s = settings.emplace_back();
                auto* cell = new brls::SelectorCell();
                cell->init("Lowest resolution", choices,
                           static_cast<int>(o2n_floor_choice(infoPtr, &cfg)), [this](int chosen) {
                               o2n_floor_set(infoPtr, &cfg, static_cast<uint32_t>(chosen));
                               saveAndRefresh();
                           });
                s.cell = cell;
                addSetting(content, s);
                s.refresh = [this, cell, &s]() {
                    cell->setSelection(static_cast<int>(o2n_floor_choice(infoPtr, &cfg)), true);
                    bool inactive = o2n_floor_inactive(infoPtr, &cfg);
                    cell->setDetailTextColor(inactive ? color::warn() : color::accent());
                    char noteBuf[256] = {};
                    o2n_floor_note(infoPtr, &cfg, noteBuf, sizeof(noteBuf));
                    setNote(s, noteBuf, inactive ? color::warn() : color::secondary());
                };
            }
        }

        {
            std::vector<std::string> choices;
            uint32_t n = o2n_texture_choices();
            choices.reserve(n);
            for (uint32_t i = 0; i < n; ++i)
            {
                char buf[16] = {};
                o2n_texture_value(i, buf, sizeof(buf));
                choices.emplace_back(buf);
            }
            Setting& s = settings.emplace_back();
            auto* cell = new brls::SelectorCell();
            cell->init("Texture size", choices, static_cast<int>(o2n_texture_choice(&cfg)),
                       [this](int chosen) {
                           o2n_texture_set(&cfg, static_cast<uint32_t>(chosen));
                           saveAndRefresh();
                       });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [this, cell, &s]() {
                cell->setSelection(static_cast<int>(o2n_texture_choice(&cfg)), true);
                cell->setDetailTextColor(color::accent());
                char noteBuf[256] = {};
                o2n_texture_note(&cfg, noteBuf, sizeof(noteBuf));
                setNote(s, noteBuf, color::secondary());
            };
        }

        for (uint32_t i = 0; i < optionCount; ++i)
        {
            if (optionRows[i].swaps)
                addOptionRow(optionRows[i]);
        }
    }

    void buildGameOptions()
    {
        bool any = false;
        for (uint32_t i = 0; i < optionCount; ++i)
        {
            if (!optionRows[i].swaps)
            {
                any = true;
                break;
            }
        }
        if (!any)
            return;

        content->addView(section("Game options"));
        for (uint32_t i = 0; i < optionCount; ++i)
        {
            if (!optionRows[i].swaps)
                addOptionRow(optionRows[i]);
        }
    }

    void buildMemoryAndCpu()
    {
        content->addView(section("Memory and CPU"));
        addBoolRow("RAM compression", &cfg.ram_compression,
                   "Does: when memory runs short, packs away memory the game is not using, with "
                   "short pauses. Does not: add memory, or change anything while memory is not "
                   "short");

        Setting& s = settings.emplace_back();
        auto* cell = new brls::SelectorCell();
        cell->init("4th CPU core", {"Off", "Runtime", "Runtime + game"},
                   coreToIndex(cfg.fourth_core), [this](int chosen) {
                       if (chosen >= 0 && chosen < 3)
                       {
                           cfg.fourth_core     = kCoreValues[chosen];
                           cfg.fourth_core_set = true;
                           saveAndRefresh();
                       }
                   });
        s.cell = cell;
        addSetting(content, s);
        const std::string coreNote =
            "Does: lets part of the game use the console's 4th CPU core, which a Switch 1 game "
            "normally cannot. Runtime: the graphics helper only. Runtime + game: also game "
            "threads that ask for it. Does not: change clock speeds";
        s.refresh = [this, cell, &s, coreNote]() {
            cell->setSelection(coreToIndex(cfg.fourth_core), true);
            setNote(s, coreNote);
        };
    }

    void buildEvents()
    {
        if (!loadedInfo || (!loadedInfo->online_events && loadedInfo->event_count == 0))
            return;

        content->addView(section("Events"));
        {
            Setting& s = settings.emplace_back();
            auto* cell = new brls::BooleanCell();
            cell->init("Online events", cfg.online_events, [this](bool on) {
                cfg.online_events     = on;
                cfg.online_events_set = true;
                saveAndRefresh();
            });
            s.cell = cell;
            addSetting(content, s);
            const std::string evNote =
                "The game sees a network and a checked clock; needed for online events and "
                "self-hosted Cloud Islands";
            s.refresh = [this, cell, &s, evNote]() {
                cell->setOn(cfg.online_events, false);
                setNote(s, evNote);
            };
        }

        if (loadedInfo->event_count == 0)
            return;

        auto choices = std::make_shared<std::vector<std::string>>();
        auto dates   = std::make_shared<std::vector<uint32_t>>();
        choices->push_back("Real time");
        dates->push_back(0);

        uint32_t initialDate = cfg.clock_date;
        bool matchedInitial  = (initialDate == 0);
        for (uint32_t k = 0; k < loadedInfo->event_count; ++k)
        {
            uint32_t start = loadedInfo->event_start[k];
            if (start == initialDate)
                matchedInitial = true;
            choices->push_back(std::string(loadedInfo->event_label[k]) + " (" +
                               formatYyyymmdd(start) + ")");
            dates->push_back(start);
        }
        if (initialDate != 0 && !matchedInitial)
        {
            choices->push_back("Date " + formatYyyymmdd(initialDate));
            dates->push_back(initialDate);
        }

        auto indexForDate = [dates](uint32_t d) {
            if (d == 0)
                return 0;
            for (size_t i = 1; i < dates->size(); ++i)
            {
                if ((*dates)[i] == d)
                    return static_cast<int>(i);
            }
            return 0;
        };

        Setting& s = settings.emplace_back();
        auto* cell = new brls::SelectorCell();
        cell->init("Event", *choices, indexForDate(cfg.clock_date), [this, dates](int chosen) {
            if (chosen >= 0 && static_cast<size_t>(chosen) < dates->size())
            {
                cfg.clock_date = (*dates)[chosen];
                saveAndRefresh();
            }
        });
        s.cell = cell;
        addSetting(content, s);
        s.refresh = [this, cell, indexForDate, &s]() {
            cell->setSelection(indexForDate(cfg.clock_date), true);
            if (cfg.clock_date == 0)
                setNote(s, "The console's own date and time");
            else
                setNote(s, "The game's clock starts at noon of " + formatYyyymmdd(cfg.clock_date) +
                               " and runs on from there");
        };
    }

    void buildExtras()
    {
        content->addView(section("Extras"));
        addBoolRow("Status overlay", &cfg.overlay, "FPS, memory and log on screen");
        addBoolRow("Video recording", &cfg.video_capture, "Hold Capture to record. Uses 96 MiB");
        addBoolRow("Console language", &cfg.system_language,
                   "Experimental: start the game in the console's language (Korean, Chinese)");

        Setting& s = settings.emplace_back();
        auto* cell = new brls::SelectorCell();
        cell->init("Loading screen", {"Light", "Dark", "Ditto", "Off"}, static_cast<int>(cfg.loading_screen),
                   [this](int chosen) {
                       if (chosen >= 0 && chosen < static_cast<int>(O2N_LOADING_CHOICES))
                       {
                           cfg.loading_screen = static_cast<uint32_t>(chosen);
                           saveAndRefresh();
                       }
                   });
        s.cell = cell;
        addSetting(content, s);
        s.refresh = [this, cell, &s]() {
            cell->setSelection(static_cast<int>(cfg.loading_screen), true);
            setNote(s, cfg.loading_screen == O2N_LOADING_DITTO
                           ? "The game's own loading screen, longer. Your Switch saves it the first "
                             "time you load a world, and shows it from the next start on. Until "
                             "then: Light"
                           : "A picture while the game starts, in place of the black screen. Off: "
                             "the game's own");
        };
    }

    void buildExperimental(const Game& game)
    {
        content->addView(section("Experimental (off by default)"));
        auto* warnCard = card();
        warnCard->addView(note("These options can affect stability. Turn them off if you see "
                               "visual glitches, slower gameplay or crashes.",
                               17));
        content->addView(warnCard);

        addBoolRow("Read ahead", &cfg.romfs_read_ahead,
                   "Does: serves small game file reads from a 256 KiB buffer while loading. Does "
                   "not: make loading faster in our tests so far");
        addBoolRow("Prepare small GPU pools early", &cfg.gpu_pool_premap,
                   "Does: sets up small graphics memory pools before the game asks. Does not: "
                   "change the picture. Uses a little more memory");
        addBoolRow("Frame generation (LSFG, experimental)", &cfg.frame_gen,
                   "Adds intermediate frames at the 30 fps limit. May cause input lag, glitches "
                   "or instability. Requires shaders prepared on your PC from your own "
                   "Lossless.dll.");

        content->addView(note("LSFG status: " + buildLsfgStatus(game, cfg.frame_gen)));
    }

    void buildTroubleshooting()
    {
        content->addView(section("Troubleshooting (for bug reports; slows the game)"));
        addBoolRow("Diagnostics", &cfg.diagnostics,
                   "Does: writes start-up tests, GPU timings and dumps to the log. Does not: help "
                   "unless you are sending a log. Heavy, pauses at dumps");
        addBoolRow("Per-draw GPU timing", &cfg.draw_timing,
                   "Times each draw in 1 of 150 frames (those run slower)");
        addBoolRow("Glitch capture", &cfg.draw_dump_sticks,
                   "Press both sticks at a glitch to save those frames. Once per start; picture "
                   "freezes a few seconds");

        {
            Setting& s = settings.emplace_back();
            auto* cell = new brls::SelectorCell();
            cell->init("Log detail", {"Off", "Errors only", "Normal", "Debug", "Everything"},
                       cfg.log_level + 1, [this](int chosen) {
                           cfg.log_level = chosen - 1;
                           saveAndRefresh();
                       });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [this, cell, &s]() {
                cell->setSelection(cfg.log_level + 1, true);
                /* The runtime logs at Normal anyway while the game's Testing
                   features switch is on (o2n_mods_want_log). */
                const bool forced = cfg.log_level < O2N_LOG_INFO &&
                                    testingOn(games()[gameIndex].dir());
                setNote(s, forced ? "Normal while Testing features is on in the game"
                                  : "Off writes no logs");
            };
        }

        auto addTraceSelector = [this](const std::string& title, O2nTraceMode* field) {
            std::vector<std::string> choices;
            for (int m = 0; m < 3; ++m)
                choices.push_back(capitalizeFirst(o2n_trace_name(static_cast<O2nTraceMode>(m))));
            Setting& s = settings.emplace_back();
            auto* cell = new brls::SelectorCell();
            cell->init(title, choices, static_cast<int>(*field), [this, field](int chosen) {
                *field = static_cast<O2nTraceMode>(chosen);
                saveAndRefresh();
            });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [cell, field, &s]() {
                cell->setSelection(static_cast<int>(*field), true);
                setNote(s, "First: each call once + failures. All: every call (slow)");
            };
        };

        addTraceSelector("System call log", &cfg.svc_trace);
        addTraceSelector("Service call log", &cfg.ipc_trace);

        {
            Setting& s = settings.emplace_back();
            auto* cell = new brls::SelectorCell();
            cell->init("Start mode", {"Self-test only", "Load only", "Normal"},
                       static_cast<int>(cfg.boot_stop), [this](int chosen) {
                           cfg.boot_stop = static_cast<O2nBootStop>(chosen);
                           saveAndRefresh();
                       });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [this, cell, &s]() {
                cell->setSelection(static_cast<int>(cfg.boot_stop), true);
                setNote(s, "");
            };
        }

        {
            std::vector<std::string> choices;
            uint32_t n = o2n_retry_choice_count();
            choices.reserve(n);
            for (uint32_t i = 0; i < n; ++i)
            {
                uint32_t v = o2n_retry_choice_value(i);
                choices.push_back(v == 0 ? "Off" : "After " + std::to_string(v));
            }
            Setting& s = settings.emplace_back();
            auto* cell = new brls::SelectorCell();
            cell->init("Stop on repeated errors", choices,
                       static_cast<int>(o2n_retry_choice_index(cfg.retry_stop)),
                       [this](int chosen) {
                           cfg.retry_stop = o2n_retry_choice_value(static_cast<uint32_t>(chosen));
                           saveAndRefresh();
                       });
            s.cell = cell;
            addSetting(content, s);
            s.refresh = [this, cell, &s]() {
                cell->setSelection(static_cast<int>(o2n_retry_choice_index(cfg.retry_stop)), true);
                setNote(s, cfg.retry_stop != 0 ? "Ends the game after this many failures in a row"
                                               : "");
            };
        }
    }

    void buildReset(const Game& game)
    {
        content->addView(section("Reset"));
        auto* c = card();
        c->addView(note("Every setting above back to its default", 17));
        auto* r = row();
        r->setMarginTop(14);
        std::string name = game.displayName();
        auto* btn        = button("Reset to defaults", ButtonKind::Plain, [this, name]() {
            confirm("Reset all settings of " + name + " to their defaults?", "Reset",
                    [this]() {
                        if (!o2n_config_reset(&cfg, loadedInfo, settingsPath.c_str()))
                        {
                            alert("Couldn't reset", "Could not delete " + settingsPath + ".");
                            return;
                        }
                        refreshAll();
                        toast("Settings reset");
                    },
                    true);
        });
        btn->setWidth(240);
        r->addView(btn);
        c->addView(r);
        content->addView(c);
    }

    void buildDetails(const Game& game)
    {
        content->addView(section("Details"));
        auto* c = card();
        c->addView(note(buildDetailsText(game), 17));
        content->addView(c);
    }
};

} // namespace

brls::View* makeGameTab(int index)
{
    return new GameTab(index);
}

} // namespace o2n::ui
