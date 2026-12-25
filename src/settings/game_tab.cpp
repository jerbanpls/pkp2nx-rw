// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The tab of one game: its settings in sections, then what is known about its files.

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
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

// Defined by their full names: what does not match the header does not compile.
using namespace o2n::ui;

namespace
{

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
// (src/runtime/romfs_list.c, docs/language-packs.md): its files that the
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
    if (used > 64) { // ROMFS_LANGPACK_FILES in src/runtime/romfs_list.h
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
    if (o2n_dump_discover(game.dir.c_str(), &dump, err, sizeof(err)) != 0)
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
        "\n" + langpackLine(game.dir + "/" + O2N_LANGPACK_DIR, dump.romfs);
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

// What one of the C functions writes into a buffer of this size.
template <size_t SIZE = 256, class Write>
std::string written(Write write)
{
    char out[SIZE] = {};
    write(out, sizeof(out));
    return out;
}

// The words of a choice, one for each number from 0 on.
template <class Word>
std::vector<std::string> wordsFor(uint32_t count, Word word)
{
    std::vector<std::string> out;
    for (uint32_t i = 0; i < count; ++i)
        out.push_back(word(i));
    return out;
}

// What stands under a setting.
struct Remark
{
    std::string words;
    bool idle = false; // the setting has no effect at the moment, and says why
};
using Remarks = std::function<Remark()>;

// For a setting that always says the same.
Remarks always(const std::string& words)
{
    return [words] { return Remark{words}; };
}

class GameTab : public Page
{
  public:
    GameTab(const Game& of, int itsTab)
        : game(of), tab(itsTab), info(game.info.get()), file(game.settingsPath())
    {
        const Game* const now = runningGame();
        const bool runs       = now && now->folder == game.folder;

        o2n_config_load(&cfg, file.c_str());
        if (info)
        {
            o2n_config_game_defaults(&cfg, info);
            o2n_config_prune_options(&cfg, info);
            options.resize(O2N_OPTION_MAX);
            options.resize(o2n_option_rows(info, options.data(), O2N_OPTION_MAX));
        }

        addHead(runs);
        addGraphics();
        addGameOptions();
        addMemoryAndCpu();
        addEvents();
        addExtras();
        addExperimental();
        addTroubleshooting();
        addReset();
        add({section("Details"), card({note(buildDetailsText(game), 17.0f)})});
        if (!runs)
            add({section("Remove"), removeCard(game, tab)});
        showAll();
    }

    ~GameTab() override
    {
        *alive = false;
    }

  private:
    const Game game;
    const int tab;
    const O2nGameInfo* const info; // of `game`; null when it is not set up
    const std::string file;        // the settings
    O2nConfig cfg{};
    std::vector<O2nOptionRow> options; // the actions of the cells point into it
    std::vector<std::function<void()>> shown;
    // For work on the background thread that is done when the page may be gone.
    const std::shared_ptr<bool> alive = std::make_shared<bool>(true);

    // ---- One setting ----

    // Puts a cell on the page. `value` brings it up to date, `remarks` its note.
    void addSetting(brls::DetailCell* cell, std::function<void(bool idle)> value, Remarks remarks)
    {
        auto* setting = new Setting(cell);
        add({setting});
        shown.push_back([setting, value, remarks] {
            const Remark remark = remarks();
            value(remark.idle);
            setting->say(remark.words, remark.idle ? color.warn : color.secondary);
        });
    }

    void addSwitch(const std::string& title, std::function<bool()> read,
                   std::function<void(bool)> write, Remarks remarks)
    {
        auto* cell = new brls::BooleanCell();
        cell->init(title, read(), [this, write](bool on) {
            write(on);
            save();
        });
        addSetting(cell, [cell, read](bool) { cell->setOn(read(), false); }, remarks);
    }

    // For a switch that is no more than one flag of the settings.
    void addSwitch(const std::string& title, bool O2nConfig::*flag, Remarks remarks)
    {
        addSwitch(
            title, [this, flag] { return cfg.*flag; }, [this, flag](bool on) { cfg.*flag = on; },
            remarks);
    }

    // One of several; `read` and `write` count them from 0.
    void addChoice(const std::string& title, const std::vector<std::string>& words,
                   std::function<uint32_t()> read, std::function<void(uint32_t)> write,
                   Remarks remarks)
    {
        auto* cell = new brls::SelectorCell();
        cell->init(title, words, static_cast<int>(read()),
                   [this, write, count = words.size()](int chosen) {
                       if (chosen < 0 || static_cast<size_t>(chosen) >= count)
                           return;
                       write(static_cast<uint32_t>(chosen));
                       save();
                   });
        addSetting(
            cell,
            [cell, read](bool idle) {
                cell->setSelection(static_cast<int>(read()), true);
                cell->setDetailTextColor(idle ? color.warn : color.accent);
            },
            remarks);
    }

    void showAll()
    {
        for (const auto& show : shown)
            show();
    }

    // After every change. All settings are shown anew, as one can change what another says.
    void save()
    {
        if (!o2n_config_save(&cfg, file.c_str()))
            alert("Couldn't save", "Could not write " + file + ".");
        showAll();
    }

    // ---- The parts of the page, from the top ----

    void addHead(bool runs)
    {
        brls::Label* const name = text(game.displayName(), 28.0f);
        name->setSingleLine(true);
        name->setShrink(1.0f);
        brls::Box* const state = !info  ? pill("Not set up", color.bad)
                                 : runs ? pill("Running", color.warn)
                                        : pill("Installed", color.good);
        state->setShrink(0.0f);
        state->setMarginLeft(16.0f);
        brls::Box* const top = row({name, state});
        top->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

        brls::Label* const size = note("On the SD card: counting...", 17.0f);
        add({card({
            top,
            spaced(4.0f, note(info ? "Title ID " + hex16(info->title_id)
                                   : "game.ini missing. Upload again with sdftp.py push-game",
                              17.0f)),
            spaced(4.0f, size),
        })});
        // A game has thousands of files: counted on the background thread.
        brls::async([size, alive = alive, dir = game.dir] {
            const std::string bytes = sizeText(folderBytes(dir));
            brls::sync([size, alive, bytes] {
                if (*alive)
                    size->setText("On the SD card: " + bytes +
                                  " (the HOME menu shows only the installed title)");
            });
        });

        if (!runs)
            return;
        brls::Box* const banner = spaced(
            16.0f,
            card({text("Running", 20.0f, color.warn),
                  spaced(4.0f, note("Close the game from the HOME menu to apply changes."))}));
        banner->setBorderColor(color.warn);
        add({banner});
    }

    void addGraphics()
    {
        add({section("Graphics")});
        const bool sized = info && o2n_graphics_rows(info);
        std::vector<std::string> sizes; // of the picture, from the largest
        if (sized)
        {
            O2nSize known[O2N_RENDER_SIZE_MAX]{};
            sizes = wordsFor(o2n_render_sizes(info, known, O2N_RENDER_SIZE_MAX), [this](uint32_t i) {
                return written([&](char* out, size_t room) { o2n_size_text(info, i, out, room); });
            });
            addRenderSize(sizes);
            addUpscaling();
        }
        addFpsLimit();
        if (sized && o2n_dynamic_rows(info))
        {
            if (!sizes.empty())
                sizes.erase(sizes.begin()); // the lowest size is below the largest
            addDynamicResolution(sizes);
        }
        addTextureSize();
        for (const O2nOptionRow& row : options)
            if (row.swaps)
                addOption(row);
    }

    void addRenderSize(const std::vector<std::string>& sizes)
    {
        addChoice(
            "Render resolution", sizes, [this] { return o2n_render_choice(info, &cfg); },
            [this](uint32_t chosen) { o2n_render_set(info, &cfg, chosen); },
            [this] {
                return Remark{written(
                    [&](char* out, size_t room) { o2n_render_note(info, &cfg, out, room); })};
            });
    }

    void addUpscaling()
    {
        const auto word = [this](uint32_t i) {
            return written<64>(
                [&](char* out, size_t room) { o2n_upscale_value(info, i, out, room); });
        };
        addChoice(
            "Upscaling", wordsFor(o2n_upscale_choices(info), word),
            [this] { return o2n_upscale_choice(info, &cfg); },
            [this](uint32_t chosen) { o2n_upscale_set(info, &cfg, chosen); },
            [this] {
                return Remark{written([&](char* out, size_t room) {
                                  o2n_upscale_note(info, &cfg, out, room);
                              }),
                              o2n_upscale_inactive(info, &cfg)};
            });
    }

    void addFpsLimit()
    {
        const auto word = [this](uint32_t i) {
            const uint32_t fps = o2n_fps_choice_value(info, i);
            return fps ? std::to_string(fps) + " fps" : "Off";
        };
        addChoice(
            "FPS limit", wordsFor(o2n_fps_choice_count(info), word),
            [this] { return o2n_fps_choice_index(info, cfg.fps_limit); },
            [this](uint32_t chosen) { cfg.fps_limit = o2n_fps_choice_value(info, chosen); },
            [this] {
                const char* words = o2n_fps_note(info, &cfg);
                return Remark{words ? words : ""};
            });
    }

    // `floors`: every size but the largest.
    void addDynamicResolution(const std::vector<std::string>& floors)
    {
        addSwitch("Dynamic resolution", &O2nConfig::dynamic, [this] {
            return Remark{written([&](char* out, size_t room) {
                              o2n_dynamic_note(info, &cfg, out, room);
                          }),
                          o2n_dynamic_inactive(info, &cfg)};
        });
        addChoice(
            "Lowest resolution", floors, [this] { return o2n_floor_choice(info, &cfg); },
            [this](uint32_t chosen) { o2n_floor_set(info, &cfg, chosen); },
            [this] {
                return Remark{written([&](char* out, size_t room) {
                                  o2n_floor_note(info, &cfg, out, room);
                              }),
                              o2n_floor_inactive(info, &cfg)};
            });
    }

    void addTextureSize()
    {
        const auto word = [](uint32_t i) {
            return written([&](char* out, size_t room) { o2n_texture_value(i, out, room); });
        };
        addChoice(
            "Texture size", wordsFor(o2n_texture_choices(), word),
            [this] { return o2n_texture_choice(&cfg); },
            [this](uint32_t chosen) { o2n_texture_set(&cfg, chosen); },
            [this] {
                return Remark{written(
                    [&](char* out, size_t room) { o2n_texture_note(&cfg, out, room); })};
            });
    }

    // An option of the game's own, or a group of which one is on. `row` is one of `options`.
    void addOption(const O2nOptionRow& row)
    {
        const std::string title = written<96>(
            [&](char* out, size_t room) { o2n_option_row_title(info, &row, out, room); });
        const auto read = [this, &row] {
            return static_cast<uint32_t>(o2n_option_row_choice(info, &cfg, &row));
        };
        const auto write = [this, &row](uint32_t chosen) {
            if (!o2n_option_row_set(info, &cfg, &row, static_cast<int>(chosen)))
                alert("Too many options", "settings.ini holds at most " +
                                              std::to_string(O2N_OPTION_MAX) + " option choices.");
        };
        const auto remarks = [this, &row] {
            return Remark{written([&](char* out, size_t room) {
                o2n_option_row_note(info, &cfg, &row, out, room);
            })};
        };
        if (!row.group)
        {
            addSwitch(title, [read] { return read() != 0; }, write, remarks);
            return;
        }
        const auto word = [this, &row](uint32_t i) {
            return written<64>([&](char* out, size_t room) {
                o2n_option_row_value(info, &row, static_cast<int>(i), out, room);
            });
        };
        addChoice(title, wordsFor(o2n_option_row_choices(&row), word), read, write, remarks);
    }

    // Those that swap shaders stand under Graphics.
    void addGameOptions()
    {
        bool titled = false;
        for (const O2nOptionRow& row : options)
        {
            if (row.swaps)
                continue;
            if (!std::exchange(titled, true))
                add({section("Game options")});
            addOption(row);
        }
    }

    void addMemoryAndCpu()
    {
        add({section("Memory and CPU")});
        addSwitch("RAM compression", &O2nConfig::ram_compression,
                  always("Does: when memory runs short, packs away memory the game is not using, "
                         "with short pauses. Does not: add memory, or change anything while memory "
                         "is not short"));

        // What the settings call them, in the order of the words.
        static constexpr uint32_t CORE[] = {0, 2, 1};
        addChoice(
            "4th CPU core", {"Off", "Runtime", "Runtime + game"},
            [this] {
                const auto* at = std::find(std::begin(CORE), std::end(CORE), cfg.fourth_core);
                return at == std::end(CORE) ? 0u : static_cast<uint32_t>(at - CORE);
            },
            [this](uint32_t chosen) {
                cfg.fourth_core     = CORE[chosen];
                cfg.fourth_core_set = true; // or a game's own default would replace it
            },
            always("Does: lets part of the game use the console's 4th CPU core, which a Switch 1 "
                   "game normally cannot. Runtime: the graphics helper only. Runtime + game: also "
                   "game threads that ask for it. Does not: change clock speeds"));
    }

    void addEvents()
    {
        if (!info || (!info->online_events && info->event_count == 0))
            return;
        add({section("Events")});
        addSwitch(
            "Online events", [this] { return cfg.online_events; },
            [this](bool on) {
                cfg.online_events     = on;
                cfg.online_events_set = true;
            },
            always("The game sees a network and a checked clock; needed for online events and "
                   "self-hosted Cloud Islands"));
        if (info->event_count > 0)
            addEventDate();
    }

    // The day the game's clock starts at: the real one (0), that of an event, or one that was
    // written into the settings by hand.
    void addEventDate()
    {
        std::vector<uint32_t> days     = {0};
        std::vector<std::string> words = {"Real time"};
        for (uint32_t i = 0; i < info->event_count; ++i)
        {
            days.push_back(info->event_start[i]);
            words.push_back(std::string(info->event_label[i]) + " (" + formatYyyymmdd(days.back()) +
                            ")");
        }
        const auto placeOf = [](const std::vector<uint32_t>& all, uint32_t day) {
            return static_cast<size_t>(std::find(all.begin(), all.end(), day) - all.begin());
        };
        if (placeOf(days, cfg.clock_date) == days.size())
        {
            days.push_back(cfg.clock_date);
            words.push_back("Date " + formatYyyymmdd(cfg.clock_date));
        }

        addChoice(
            "Event", words,
            [this, days, placeOf] {
                const size_t place = placeOf(days, cfg.clock_date);
                return static_cast<uint32_t>(place < days.size() ? place : 0);
            },
            [this, days](uint32_t chosen) { cfg.clock_date = days[chosen]; },
            [this] {
                if (cfg.clock_date == 0)
                    return Remark{"The console's own date and time"};
                return Remark{"The game's clock starts at noon of " +
                              formatYyyymmdd(cfg.clock_date) + " and runs on from there"};
            });
    }

    void addExtras()
    {
        add({section("Extras")});
        addSwitch("Status overlay", &O2nConfig::overlay, always("FPS, memory and log on screen"));
        addSwitch("Video recording", &O2nConfig::video_capture,
                  always("Hold Capture to record. Uses 96 MiB"));
        addSwitch("Console language", &O2nConfig::system_language,
                  always("Experimental: start the game in the console's language (Korean, "
                         "Chinese)"));
        // in the order of O2N_LOADING_*
        addChoice(
            "Loading screen", {"Light", "Dark", "Ditto", "Off"},
            [this] { return cfg.loading_screen; },
            [this](uint32_t chosen) { cfg.loading_screen = chosen; },
            [this] {
                if (cfg.loading_screen == O2N_LOADING_DITTO)
                    return Remark{"The game's own loading screen, longer. Your Switch saves it the "
                                  "first time you load a world, and shows it from the next start "
                                  "on. Until then: Light"};
                return Remark{"A picture while the game starts, in place of the black screen. Off: "
                              "the game's own"};
            });
    }

    void addExperimental()
    {
        add({section("Experimental (off by default)"),
             card({note("These options can affect stability. Turn them off if you see visual "
                        "glitches, slower gameplay or crashes.",
                        17.0f)})});
        addSwitch("Read ahead", &O2nConfig::romfs_read_ahead,
                  always("Does: serves small game file reads from a 256 KiB buffer while loading. "
                         "Does not: make loading faster in our tests so far"));
        addSwitch("Prepare small GPU pools early", &O2nConfig::gpu_pool_premap,
                  always("Does: sets up small graphics memory pools before the game asks. Does "
                         "not: change the picture. Uses a little more memory"));
        addSwitch("Frame generation (LSFG, experimental)", &O2nConfig::frame_gen,
                  always("Adds intermediate frames at the 30 fps limit. May cause input lag, "
                         "glitches or instability. Requires shaders prepared on your PC from your "
                         "own Lossless.dll."));
        add({note("LSFG status: " + buildLsfgStatus(game, cfg.frame_gen))});
    }

    void addTroubleshooting()
    {
        add({section("Troubleshooting (for bug reports; slows the game)")});
        addSwitch("Diagnostics", &O2nConfig::diagnostics,
                  always("Does: writes start-up tests, GPU timings and dumps to the log. Does not: "
                         "help unless you are sending a log. Heavy, pauses at dumps"));
        addSwitch("Per-draw GPU timing", &O2nConfig::draw_timing,
                  always("Times each draw in 1 of 150 frames (those run slower)"));
        addSwitch("Glitch capture", &O2nConfig::draw_dump_sticks,
                  always("Press both sticks at a glitch to save those frames. Once per start; "
                         "picture freezes a few seconds"));

        // Off is -1 in the settings.
        addChoice(
            "Log detail", {"Off", "Errors only", "Normal", "Debug", "Everything"},
            [this] { return static_cast<uint32_t>(cfg.log_level + 1); },
            [this](uint32_t chosen) { cfg.log_level = static_cast<int>(chosen) - 1; },
            [this] {
                // The runtime logs at Normal anyway while the game's Testing features switch is
                // on (o2n_mods_want_log).
                const bool forced = cfg.log_level < O2N_LOG_INFO && testingOn(game.dir);
                return Remark{forced ? "Normal while Testing features is on in the game"
                                     : "Off writes no logs"};
            });
        addTrace("System call log", &O2nConfig::svc_trace);
        addTrace("Service call log", &O2nConfig::ipc_trace);
        addChoice(
            "Start mode", {"Self-test only", "Load only", "Normal"},
            [this] { return static_cast<uint32_t>(cfg.boot_stop); },
            [this](uint32_t chosen) { cfg.boot_stop = static_cast<O2nBootStop>(chosen); },
            always(""));

        const auto word = [](uint32_t i) {
            const uint32_t failures = o2n_retry_choice_value(i);
            return failures ? "After " + std::to_string(failures) : "Off";
        };
        addChoice(
            "Stop on repeated errors", wordsFor(o2n_retry_choice_count(), word),
            [this] { return o2n_retry_choice_index(cfg.retry_stop); },
            [this](uint32_t chosen) { cfg.retry_stop = o2n_retry_choice_value(chosen); },
            [this] {
                return Remark{cfg.retry_stop ? "Ends the game after this many failures in a row"
                                             : ""};
            });
    }

    void addTrace(const std::string& title, O2nTraceMode O2nConfig::*mode)
    {
        const auto word = [](uint32_t i) {
            return capitalizeFirst(o2n_trace_name(static_cast<O2nTraceMode>(i)));
        };
        addChoice(
            title, wordsFor(O2N_TRACE_ALL + 1, word),
            [this, mode] { return static_cast<uint32_t>(cfg.*mode); },
            [this, mode](uint32_t chosen) { cfg.*mode = static_cast<O2nTraceMode>(chosen); },
            always("First: each call once + failures. All: every call (slow)"));
    }

    void addReset()
    {
        const auto ask = [this] {
            confirm("Reset all settings of " + game.displayName() + " to their defaults?", "Reset",
                    [this] { reset(); });
        };
        add({section("Reset"),
             card({note("Every setting above back to its default", 17.0f),
                   spaced(14.0f, row({button("Reset to defaults", ButtonKind::Plain, ask,
                                             240.0f)}))})});
    }

    // Without a settings file every setting is at its default.
    void reset()
    {
        if (!o2n_config_reset(&cfg, info, file.c_str()))
        {
            alert("Couldn't reset", "Could not delete " + file + ".");
            return;
        }
        showAll();
        toast("Settings reset");
    }
};

} // namespace

brls::View* o2n::ui::makeGameTab(const Game& game, int tab)
{
    return new GameTab(game, tab);
}
