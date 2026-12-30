// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The tab of one game: its settings in sections, then what is known about its files.

#include "cloud_islands.hpp"
#include "games.hpp"
#include "kit.hpp"
#include "langpack.hpp"
#include "link_play.hpp"
#include "mods_file.hpp"
#include "platform.h"
#include "save_steps.hpp"
#include "screens.hpp"
#include "update.hpp"
#include "../save_editor/save_fields.hpp"

#include <algorithm>
#include <atomic>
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
    // The game writes no last word while it is open, nor when it is closed on the HOME Menu, as
    // most players do. Neither is a run that went wrong.
    if (runningGame() || summary.rfind(NO_LAST_WORD, 0) == 0)
        st.partial = false;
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

// The line of mods.ini for the game without our mods (mods/pokopia/pkp_mods.cpp).
const char* const VANILLA = "vanilla";

// The game's mods.ini has "testing = on" (Pokopia's Testing features
// switch; other games have no such line), and the mods work with the version
// of the game that is here.
bool testingOn(const std::string& dir)
{
    const o2n::save::Layout* const version =
        o2n::save::layout_of_game(swupd::installedGame({o2n_ui_root(), "", 0}).module);
    if (version && std::string(version->label) != "3.0.0") {
        return false;
    }
    return modSwitch(dir, "testing") && !modSwitch(dir, VANILLA);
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
        "\n" + langpackLine(game.info.get(), game.dir + "/" + O2N_LANGPACK_DIR, dump.romfs);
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
                  "\nmain.npdm: made for %s, main thread priority %u, core %u, stack 0x%x bytes",
                  npdm.switch2 ? "Switch 2" : "Switch 1", npdm.main_priority, npdm.main_core,
                  npdm.main_stack_size);
    out += line;
    out += pack;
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
    GameTab(const Game& of, GamePart part, int itsTab)
        : game(of), tab(itsTab), info(game.info.get()), file(game.settingsPath())
    {
        refreshApp();
        const Game* const now = runningGame();
        const bool runs       = now && now->folder == game.folder;

        readable = o2n_config_load(&cfg, file.c_str());
        if (info)
        {
            o2n_config_game_defaults(&cfg, info);
            o2n_config_prune_options(&cfg, info);
            options.resize(O2N_OPTION_MAX);
            options.resize(o2n_option_rows(info, options.data(), O2N_OPTION_MAX));
        }

        if (runs)
            addRunning();
        switch (part)
        {
            case GamePart::Picture:
                addGraphics();
                addGameOptions();
                break;
            case GamePart::Extras:
                addSaveEditor();
                addLoadingScreen();
                addEvents();
                addExtras();
                addMemoryAndCpu();
                addExperimental();
                break;
            case GamePart::Repair:
                addReset();
                addTroubleshooting();
                addHead(runs);
                add({section("Details"), card({note(buildDetailsText(game), 17.0f)})});
                if (!runs)
                    add({section("Remove"), removeCard(game, tab)});
                break;
        }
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
    bool readable = false; // else a save would lose what the file says
    std::vector<O2nRow> options; // the actions of the cells point into it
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

    // For a switch that is no more than one flag of the settings, without a bit in `chosen`.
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

    // ---- The rows of the settings model ----

    std::vector<std::string> valuesOf(const O2nRow& row, uint32_t count) const
    {
        return wordsFor(count, [this, &row](uint32_t i) {
            return std::string(o2n_row_value(info, &row, i).s);
        });
    }

    Remarks remarksOf(const O2nRow& row)
    {
        return [this, row] {
            const O2nRowState state = o2n_row_state(info, &cfg, &row);
            return Remark{state.note.s, state.idle};
        };
    }

    void addRow(const std::string& title, const O2nRow& row)
    {
        addChoice(
            title, valuesOf(row, o2n_row_state(info, &cfg, &row).choices),
            [this, row] { return o2n_row_state(info, &cfg, &row).chosen; },
            [this, row](uint32_t chosen) { o2n_row_choose(info, &cfg, &row, chosen); },
            remarksOf(row));
    }

    void showAll()
    {
        for (const auto& show : shown)
            show();
    }

    // After every change. All settings are shown anew, as one can change what another says.
    bool save()
    {
        const bool saved = readable && o2n_config_save(&cfg, file.c_str());
        if (!saved)
            alert("Couldn't Save", "Could not write " + file + ".");
        showAll();
        return saved;
    }

    // ---- The parts of the page, from the top ----

    void addHead(bool runs)
    {
        brls::Label* const name = text("Dump", 28.0f);
        name->setSingleLine(true);
        name->setShrink(1.0f);
        brls::Box* const state = !info  ? pill("Not Set Up", color.bad)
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
                                   : "game.ini is missing or can't be read. Copy the game to the Switch again.",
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

    }

    void addRunning()
    {
        brls::Box* const banner =
            card({text("Running", 20.0f, color.warn),
                  spaced(4.0f, note("Close the game from the HOME menu to apply changes."))});
        banner->setBorderColor(color.warn);
        add({banner});
    }

    // Only a copy from the computer brings a new game.ini; one from before PKP1.4.2 has fewer upscalers.
    bool olderList() const
    {
        const auto* end = info->option + info->option_count;
        return info->upscale_group[0] && std::none_of(info->option, end, [this](const auto& o) {
            return o.name == std::string(info->upscale_group) + ":sgsr";
        });
    }

    void addGraphics()
    {
        add({section("Main Settings"),
             card({note("Speed notes come from our own tests on a Switch Lite, in a busy town without an FPS "
                        "limit. Yours can differ.",
                        17.0f)})});
        const O2nRow render{O2N_ROW_RENDER}, floor{O2N_ROW_FLOOR};
        const bool sized = info && o2n_row_state(info, &cfg, &render).shown;
        if (sized)
        {
            addRow("3D Resolution", render);
            addRow("Upscaling", {O2N_ROW_UPSCALING});
            if (olderList())
                add({card({note("SGSR 1 and Catmull-Rom are missing here. Updates on the console do not add new "
                                "choices to this page. To get them, copy the game to the console once more with "
                                "the PKP2NX app on your computer.",
                                17.0f)})});
        }
        addRow("FPS Limit", {O2N_ROW_FPS});
        if (sized && o2n_row_state(info, &cfg, &floor).shown)
        {
            const O2nRow dynamic{O2N_ROW_DYNAMIC};
            addSwitch(
                "Dynamic Resolution", [this] { return cfg.dynamic; },
                [this, dynamic](bool on) { o2n_row_choose(info, &cfg, &dynamic, on); },
                remarksOf(dynamic));
            addRow("Lowest Resolution", floor);
        }
        addRow("Largest Texture Size", {O2N_ROW_TEXTURE});
        for (const O2nRow& row : options)
            if (row.swaps)
                addOption(row);
    }

    // An option of the game's own, or a group of which one is on. `row` is one of `options`.
    void addOption(const O2nRow& row)
    {
        const std::string title = o2n_option_title(info, &row).s;
        const auto read = [this, &row] { return o2n_row_state(info, &cfg, &row).chosen; };
        const auto write = [this, &row](uint32_t chosen) {
            if (!o2n_row_choose(info, &cfg, &row, chosen))
                alert("Too Many Options", "settings.ini holds at most " +
                                              std::to_string(O2N_OPTION_MAX) + " option choices.");
        };
        if (!row.group)
        {
            addSwitch(title, [read] { return read() != 0; }, write, remarksOf(row));
            return;
        }
        addChoice(title, valuesOf(row, o2n_row_state(info, &cfg, &row).choices), read, write,
                  remarksOf(row));
    }

    // Those that swap shaders stand under Graphics already.
    void addGameOptions()
    {
        bool titled = false;
        for (const O2nRow& row : options)
        {
            if (row.swaps)
                continue;
            if (!std::exchange(titled, true))
                add({section("More Graphics and Speed")});
            addOption(row);
        }
    }

    void addMemoryAndCpu()
    {
        add({section("Memory and CPU")});
        addSwitch(
            "RAM Compression", [this] { return cfg.ram_compression; },
            [this](bool on) {
                cfg.ram_compression = on;
                cfg.chosen |= O2N_CHOSE_RAM_COMPRESSION;
            },
            always("When memory runs short, packs memory the game is not using, with short pauses. Turn it on "
                   "if the game closes in large towns with big textures. Does nothing while memory is free"));

        // What the settings call them, in the order of the words.
        static constexpr uint32_t CORE[] = {O2N_CORE3_OFF, O2N_CORE3_SERVICE, O2N_CORE3_SHARED, O2N_CORE3_ON};
        addChoice(
            "4th CPU Core", {"Off", "PKP2NX Only", "Shared with the Game", "If the Game Asks"},
            [this] {
                if (cfg.fourth_core == O2N_CORE3_SHARED_ALTERNATE) // only by hand
                    return 2u;
                const auto* at = std::find(std::begin(CORE), std::end(CORE), cfg.fourth_core);
                return at == std::end(CORE) ? 0u : static_cast<uint32_t>(at - CORE);
            },
            [this](uint32_t chosen) {
                cfg.fourth_core = CORE[chosen];
                cfg.chosen |= O2N_CHOSE_FOURTH_CORE;
            },
            always("A Switch 1 game normally uses three of the console's four cores. PKP2NX Only: our graphics "
                   "work runs on the fourth, so the game has the others to itself. Shared with the Game: the "
                   "game's background work may use it too, for more frames where the processor is the limit. "
                   "Clock speeds stay the same"));
    }

    void addEvents()
    {
        if (!info || (!info->online_events && info->event_count == 0))
            return;
        add({section("Events")});
        addSwitch(
            "Online Events", [this] { return cfg.online_events; },
            [this](bool on) {
                cfg.online_events = on;
                cfg.chosen |= O2N_CHOSE_ONLINE_EVENTS;
            },
            always("Tells the game that it is online and its clock is right, so events with a date open. "
                   "Also needed for your own Cloud Islands. It sends nothing by itself"));
        if (info->event_count > 0)
            addEventDate();
    }

    // The day the game's clock starts at: the real one (0), that of an event, or one that was
    // written into the settings by hand.
    void addEventDate()
    {
        std::vector<uint32_t> days     = {0};
        std::vector<std::string> words = {"Real Time"};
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
                    return Remark{"The game uses the console's date and time"};
                return Remark{"Each time the game starts, its clock begins on " +
                              formatYyyymmdd(cfg.clock_date) +
                              " (noon, world time) and runs on. The console's own clock stays as it is"};
            });
    }

    void addExtras()
    {
        add({section("Extras")});
        addSwitch("Status Overlay", &O2nConfig::overlay, always("A strip at the bottom with frames a second and memory. Log lines show too when Log "
                         "Detail is on"));
        addSwitch("Video Recording", &O2nConfig::video_capture,
                  always("Hold the Capture button to save the last seconds of play. Takes 96 MB of memory from "
                         "the game the whole time, so leave it off if memory is short"));
        addSwitch("Console Language", &O2nConfig::system_language,
                  always("Starts the game in the language your console is set to, if the game has it"));
        addModTabs();
        addLinkPlay();
        addCloudIslands();
    }

    void addCloudIslands()
    {
        if (!info || !info->online_events)
            return;
        add({section("Cloud Islands")});
        auto* cell = new brls::DetailCell();
        cell->setText("Your Island Server");
        cell->registerClickAction([this](brls::View*) {
            setUpCloudIslands(cfg.cloud_host, [this, alive = alive](const std::string& address) {
                if (!*alive)
                    return false;
                const auto before = cfg;
                o2n_strlcpy(cfg.cloud_host, address.c_str(), sizeof(cfg.cloud_host));
                if (!address.empty())
                {
                    cfg.online_events = true; // or the game does not try to go online
                    cfg.chosen |= O2N_CHOSE_ONLINE_EVENTS;
                }
                if (save())
                    return true;
                cfg = before; // the row shows what the file says
                return false;
            });
            return true;
        });
        addSetting(
            cell, [this, cell](bool) { cell->setDetailText(cfg.cloud_host[0] ? cfg.cloud_host : "Set Up"); },
            [this] {
                if (cfg.cloud_host[0])
                    return Remark{"Cloud Islands goes to this server on your home network"};
                if (hasIslandCertificate())
                    return Remark{"cloud_ca.der is on the SD card, so the hosts file says where your server is. If Cloud Islands "
                                  "works, you don't need to change anything"};
                return Remark{"Cloud Islands needs your own island server on your home network. When it runs, this finds it and "
                              "sets up the game: no files to copy, no restart of the console. pkp2nx.com/cloud-server"};
            });
    }

    void addLinkPlay()
    {
        add({section("Link Play")});
        auto* cell = new brls::DetailCell();
        cell->setText("Link Play Support");
        cell->registerClickAction([this](brls::View*) {
            changeLinkPlay();
            return true;
        });
        addSetting(
            cell,
            [cell](bool) {
                const LinkPlay now = linkPlayState();
                cell->setDetailText(now == LinkPlay::Ours ? "Remove" : now == LinkPlay::Another ? "Replace" : "Install");
            },
            [] {
                const LinkPlay now = linkPlayState();
                return Remark{std::string("Link Play over your home network needs ldn_mitm, a program by spacemeowx2. ") +
                                  (now == LinkPlay::Ours      ? "It is installed and starts with the console."
                                   : now == LinkPlay::Another ? "You already have it. If Link Play works, you don't need to change anything."
                                   : now == LinkPlay::NotStarted
                                       ? "It is on the SD card, but it doesn't start with the console. Install sets that up."
                                       : "It is not installed.") +
                                  " License GPL-2.0, github.com/spacemeowx2/ldn_mitm",
                              false};
            });
        auto* own = new brls::DetailCell();
        own->setText("Use Another Version");
        own->registerClickAction([this](brls::View*) {
            chooseLinkPlayFile();
            return true;
        });
        addSetting(
            own, [own](bool) { own->setDetailText("Choose a File"); },
            always("Installs an ldn_mitm file of your own. Most players don't need this"));
    }

    void changeLinkPlay()
    {
        if (linkPlayState() == LinkPlay::Ours)
            return confirm("Remove ldn_mitm from the SD card? Link Play over your home network stops working. Restart the console afterward.",
                           "Remove", [this] {
                               const std::string wrong = removeLinkPlay();
                               alert(wrong.empty() ? "Link Play Support Removed" : "Couldn't Remove", wrong.empty() ? "Restart the console now." : wrong);
                               showAll();
                           });
        askLinkPlay(BRLS_ASSET("link-play/exefs.nsp"));
    }

    void chooseLinkPlayFile()
    {
        const std::vector<std::string> files = linkPlayFiles();
        if (files.empty())
            return alert("No File Yet", "Copy the exefs.nsp of your ldn_mitm version to " + linkPlayFolder() + " on the SD card, then come back here.");
        auto chosen = std::make_shared<int>(-1);
        auto* list = new brls::Dropdown(
            "Choose a File", files, [chosen](int number) { *chosen = number; }, 0, [this, alive = alive, chosen, files](int) {
                if (*alive && *chosen >= 0)
                    askLinkPlay(linkPlayFolder() + "/" + files[static_cast<size_t>(*chosen)]);
            });
        brls::Application::pushActivity(new brls::Activity(list));
    }

    void askLinkPlay(const std::string& file)
    {
        const std::string program = readLinkPlayFile(file);
        const bool tested = linkPlayTested(program) && linkPlayFits(o2n_ui_atmosphere());
        confirm(tested ? "Install ldn_mitm by spacemeowx2? It starts with the console and runs all the time."
                       : "PKP2NX was not tested with this ldn_mitm and your Atmosphere version. If they do not fit together, the console may not "
                         "start until you delete the folder atmosphere/contents/4200000000000010 on a computer. Install it?",
                "Install", [this, program] { finishLinkPlay(program); });
    }

    void finishLinkPlay(const std::string& program)
    {
        std::string kept;
        const std::string wrong = installLinkPlay(program, kept);
        if (wrong.empty())
            alert("Link Play Support Installed", "Restart the console now." + (kept.empty() ? std::string() : " The old version is in " + kept + "."));
        else
            alert("Couldn't Install", wrong);
        showAll();
    }

    // In mods.ini: the mods read it, not the runtime.
    void addModTabs()
    {
        static const char* const HIDE = "hide_mod_tabs";
        const auto keep = [this](const char* name, bool on) {
            if (!setModSwitch(game.dir, name, on))
                alert("Couldn't Save", "Could not write " + game.dir + "/mods.ini.");
        };
        addSwitch(
            "Vanilla Mode", [this] { return modSwitch(game.dir, VANILLA); },
            [keep](bool on) { keep(VANILLA, on); },
            always("Play the game as it came: no mods, no cheats, and none of our tabs or buttons in it. Your mods "
                   "keep their settings for when you turn this off. The next start of the game uses it"));
        addSwitch(
            "Mods and Cheats Tabs", [this] { return !modSwitch(game.dir, HIDE); },
            [keep](bool shown) { keep(HIDE, !shown); }, [this] {
                if (modSwitch(game.dir, VANILLA))
                    return Remark{"Vanilla Mode is on, so the game has none of these tabs"};
                return Remark{"Off hides the Mods, Cheats, and Testing tabs in the game's Settings. Mods that are on "
                              "stay on. The next start of the game uses it"};
            });
    }

    void addSaveEditor()
    {
        if (!hasSaves(game))
            return;
        add({section("Save Editor")});
        auto* cell = new brls::DetailCell();
        cell->setText("PokoHexNX (Beta)");
        cell->setDetailText("Open");
        cell->registerClickAction([this](brls::View*) {
            editMySave(game, [] {});
            return true;
        });
        addSetting(cell, [](bool) {},
                   always("Save editor - Auto-backup enabled"));
    }

    void addLoadingScreen()
    {
        add({section("Loading Screen")});
        // in the order of O2N_LOADING_*
        addChoice(
            "Picture While Loading", {"Light", "Dark", "Ditto", "Off"},
            [this] { return cfg.loading_screen; },
            [this](uint32_t chosen) { cfg.loading_screen = chosen; },
            [this] {
                if (cfg.loading_screen == O2N_LOADING_DITTO)
                    return Remark{"The game's own loading screen, longer. Your Switch saves it the "
                                  "first time you load a world, and shows it from the next start "
                                  "on. Until then: Light"};
                return Remark{"A picture while the game starts, in place of the black screen. The start "
                              "takes as long as before"};
            });
    }

    void addExperimental()
    {
        add({section("Experimental (Off by Default)"),
             card({note("These options can affect stability. Turn them off if you see visual "
                        "glitches, slower gameplay or crashes.",
                        17.0f)})});
        addSwitch("Read Ahead", &O2nConfig::romfs_read_ahead,
                  always("Reads game files in larger pieces. Speed: no gain in our tests so far"));
        addSwitch("Prepare Graphics Memory Early", &O2nConfig::gpu_pool_premap,
                  always("Sets up small blocks of graphics memory before they are first used. Uses a little more "
                         "memory. Speed: no gain in our tests so far"));
        addSwitch("Extra Memory (8 GB Consoles)", &O2nConfig::extra_memory,
                  always("Only for a Switch that was fitted with 8 GB: lets the game use about 550 MB more. We "
                         "could not test it. On a normal Switch it does nothing"));
        addSwitch("Frame Generation (LSFG)", &O2nConfig::frame_gen,
                  always("Shows one computed picture between two real ones, which looks smoother. The game itself "
                         "does not run faster, and buttons react a little later. Needs FPS Limit at 30 and files "
                         "made from your own Lossless.dll, here or with the PC app"));
        auto* cell = new brls::DetailCell();
        cell->setText("Make the Files");
        cell->setDetailText("Start");
        cell->registerClickAction([this](brls::View*) {
            makeLsfgFiles([this, alive = alive] {
                if (*alive)
                    showAll();
            });
            return true;
        });
        addSetting(cell, [](bool) {},
                   always("Copy Lossless.dll from your own Lossless Scaling to the folder lsfg in the PKP2NX "
                          "folder on the SD card first"));
        brls::Label* const status = note("");
        shown.push_back([this, status] {
            status->setText("LSFG status: " + buildLsfgStatus(game, cfg.frame_gen));
        });
        status->setMargins(14.0f, INSET, 0.0f, INSET); // in line with the notes above
        add({status});
    }

    void addTroubleshooting()
    {
        add({section("Troubleshooting (Only for Bug Reports)"),
             card({note("None of these makes the game better, and most slow it down. Leave them off to play.",
                        17.0f)})});
        addLogDetail();
        addSwitch("Diagnostics", &O2nConfig::diagnostics,
                  logged([this] { return cfg.diagnostics; },
                         "Writes start-up tests, graphics timings and memory details to the log. Slows the game "
                         "and stops it for moments"));
        addSwitch("Time Every Draw", &O2nConfig::draw_timing,
                  logged([this] { return cfg.draw_timing; },
                         "Times each step of drawing in 1 of 150 frames; those frames take longer"));
        addSwitch("Glitch Capture", &O2nConfig::draw_dump_sticks,
                  always("When you see a glitch, click both sticks in at once: the next two frames are saved to "
                         "the SD card. Once per start; the picture stops for a few seconds"));
        addTrace("System Call Log", &O2nConfig::svc_trace,
                 "First: the first few of each request to the console. All: every one, which is slow");
        addTrace("Service Call Log", &O2nConfig::ipc_trace,
                 "First: each kind of request once, and failures. All: every one, which is slow and needs Log "
                 "Detail at Debug");
        addChoice(
            "Start Mode", {"Self-Test Only", "Load Only", "Normal"},
            [this] { return static_cast<uint32_t>(cfg.boot_stop); },
            [this](uint32_t chosen) { cfg.boot_stop = static_cast<O2nBootStop>(chosen); },
            [this] {
                if (cfg.boot_stop == O2N_STOP_RUN)
                    return Remark{"The game starts as usual"};
                return Remark{"The game does not start: PKP2NX checks itself, writes the result and closes. Set "
                              "it back to Normal to play",
                              true};
            });

        addRow("Close on Repeated Errors", {O2N_ROW_RETRY});
    }

    // For a setting that only writes to the log: `on` tells whether it is turned on.
    Remarks logged(std::function<bool()> on, const std::string& words)
    {
        return [this, on, words] {
            if (cfg.log_level < O2N_LOG_INFO && !testingOn(game.dir))
                return Remark{words + ". Needs Log Detail at Normal or more", on()};
            return Remark{words};
        };
    }

    void addLogDetail()
    {
        // Off is -1 in the settings.
        addChoice(
            "Log Detail", {"Off", "Errors Only", "Normal", "Debug", "Everything"},
            [this] { return static_cast<uint32_t>(cfg.log_level + 1); },
            [this](uint32_t chosen) { cfg.log_level = static_cast<int>(chosen) - 1; },
            [this] {
                // The runtime logs at Normal anyway while the game's Testing Features switch is
                // on (o2n_mods_want_log).
                const bool forced = cfg.log_level < O2N_LOG_INFO && testingOn(game.dir);
                return Remark{forced ? "Normal while Testing Features is on in the game"
                                     : cfg.log_level < 0
                                         ? "Nothing is written but a short summary of the last run"
                                         : "How much goes into the log. Choose Normal before you send one"};
            });
    }

    void addTrace(const std::string& title, O2nTraceMode O2nConfig::*mode, const std::string& words)
    {
        const auto word = [](uint32_t i) {
            return capitalizeFirst(o2n_setting_word(O2N_WORDS_TRACE, static_cast<int>(i)));
        };
        addChoice(
            title, wordsFor(O2N_TRACE_ALL + 1, word),
            [this, mode] { return static_cast<uint32_t>(cfg.*mode); },
            [this, mode](uint32_t chosen) { cfg.*mode = static_cast<O2nTraceMode>(chosen); },
            logged([this, mode] { return cfg.*mode != O2N_TRACE_OFF; }, words));
    }

    void addReset()
    {
        const auto ask = [this] {
            confirm("Reset all settings to their defaults?", "Reset",
                    [this] { reset(); });
        };
        add({section("Reset"),
             card({note("Puts every setting of this app back to its default, on all pages, and lines you typed into "
                        "settings.ini yourself. Saves and the settings inside the game stay as they are",
                        17.0f),
                   spaced(14.0f, row({button("Reset to Defaults", ButtonKind::Plain, ask,
                                             240.0f)}))})});
    }

    // Without a settings file every setting is at its default.
    void reset()
    {
        if (!o2n_config_reset(&cfg, info, file.c_str()))
        {
            alert("Couldn't Reset", "Could not delete " + file + ".");
            return;
        }
        readable = true;
        showAll();
        toast("All settings are back to their defaults");
    }
};

} // namespace

brls::View* o2n::ui::makeGamePage(const Game& game, GamePart part, int number)
{
    return new GameTab(game, part, number);
}
