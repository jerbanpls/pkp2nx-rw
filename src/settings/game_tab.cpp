// One game's tab: what it is, and its settings.ini as setting rows grouped
// by what they change. Every change is saved at once; the game reads it at
// its next start.
#include <dirent.h>
#include <sys/stat.h>

#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"

extern "C" {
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
std::string titleCase(const char* s)
{
    std::string r = s ? s : "";
    if (!r.empty() && r[0] >= 'a' && r[0] <= 'z') {
        r[0] = (char)(r[0] - 'a' + 'A');
    }
    return r;
}

// Choices of the log, trace and start rows, in the order of their values
// in settings.ini (o2n_level_name and the others).
const std::vector<std::string> LOG_LEVELS = {"Off", "Errors only", "Normal", "Debug",
                                             "Everything"};
const std::vector<std::string> START_MODES = {"Self-test only", "Load only", "Normal"};
// The 4th CPU core row: its choices, and each one's fourth_core value
// (0 off, 1 on, 2 service).
const std::vector<std::string> FOURTH_CORE = {"Off", "Runtime", "Runtime + game"};
const uint32_t FOURTH_CORE_VALUE[] = {0, 2, 1};

// Frame generation's last-run status, for this game only: the record in its
// log folder counts only when it belongs to the run its last-summary.txt names
// and to the cache installed now (o2n/lsfg_status.h).
static std::string lsfgStatus(const Game& g, bool on)
{
    // Titles built before per-game logs use the shared folder.
    std::string dir = g.logDir();
    o2n_lsfg_status_t st;
    if (!o2n_lsfg_status_read((dir + "/" O2N_LSFG_STATUS_FILE).c_str(), &st)) {
        std::string shared = logDir();
        if (o2n_lsfg_status_read((shared + "/" O2N_LSFG_STATUS_FILE).c_str(), &st)) {
            dir = shared;
        }
    }
    std::string summary = readText(dir + "/last-summary.txt", 600);
    char build[24], attempt[24], key[40];
    o2n_lsfg_run_ids(summary.c_str(), build, sizeof(build), attempt, sizeof(attempt));
    o2n_lsfg_cache_key(O2N_LSFG_CACHE_DIR, key, sizeof(key));
    char line[256];
    o2n_lsfg_status_format(&st, build, attempt, key, on, line, sizeof(line));
    return line;
}

class GameTab : public Page
{
  public:
    explicit GameTab(int index) : index(index)
    {
        Game& g = games()[index];
        path = g.settingsPath();
        o2n_config_load(&cfg, path.c_str());
        gi = g.info.get();
        giLoaded = g.hasInfo ? gi : nullptr;
        if (g.hasInfo) {
            o2n_config_game_defaults(&cfg, gi);
        }
        // Choices for options the game no longer declares are dropped (only
        // when its game.ini loaded, so a missing file loses nothing).
        if (g.hasInfo) {
            o2n_config_prune_options(&cfg, gi);
        }
        nrows = g.hasInfo ? o2n_option_rows(gi, rows, O2N_OPTION_MAX) : 0;
        build(g);
        refreshAll();
    }
    ~GameTab() override
    {
        *alive = false;
    }

  private:
    int index;
    std::string path;
    O2nConfig cfg;
    const O2nGameInfo* gi;
    const O2nGameInfo* giLoaded = nullptr; // gi when its game.ini loaded
    O2nOptionRow rows[O2N_OPTION_MAX];
    uint32_t nrows = 0;
    std::deque<Setting> settings; // rows keep references to their own element
    // False once the page is gone: the size count ends after it.
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);

    void refreshAll()
    {
        for (Setting& s : settings) {
            s.refresh();
        }
    }

    void save()
    {
        if (!o2n_config_save(&cfg, path.c_str())) {
            alert("Couldn't save", "Could not write " + path + ".");
        }
        refreshAll();
    }

    void build(Game& g)
    {
        content->addView(hero(g));
        // No End button: a game ended from here (pm:shell) makes the system
        // say "The software was closed because an error occurred". The
        // HOME menu's own close does not. System keeps its
        // End button for a game stuck after that close.
        if (runningGame() == index) {
            auto c = card();
            c->setMarginTop(16);
            c->setBorderColor(color::warn());
            c->addView(text("Running", 20, color::warn()));
            auto n = note("Close the game from the HOME menu to apply changes.");
            n->setMarginTop(4);
            c->addView(n);
            content->addView(c);
        }

        // Graphics: the render resolution (both modes), how it reaches the
        // screen, the FPS limit, dynamic resolution and its floor, the
        // texture size, then the game's other shader swaps.
        content->addView(section("Graphics"));
        bool sized = g.hasInfo && o2n_graphics_rows(gi);
        if (sized) {
            addRenderRow();
            addUpscaleRow();
        }
        addFpsRow();
        if (sized && o2n_dynamic_rows(gi)) {
            addDynamicRow();
            addFloorRow();
        }
        addTextureRow();
        for (uint32_t r = 0; r < nrows; r++) {
            if (rows[r].swaps) {
                addOptionRow(r);
            }
        }

        bool other = false;
        for (uint32_t r = 0; r < nrows; r++) {
            other |= !rows[r].swaps;
        }
        if (other) {
            content->addView(section("Game options"));
            for (uint32_t r = 0; r < nrows; r++) {
                if (!rows[r].swaps) {
                    addOptionRow(r);
                }
            }
        }

        // Memory and CPU: how the console's resources are used. None of
        // these change the picture.
        content->addView(section("Memory and CPU"));
        addBool("RAM compression", &cfg.ram_compression,
                "Does: when memory runs short, packs away memory the game is not using, with short "
                "pauses. Does not: add memory, or change anything while memory is not short");
        addFourthCore();

        if (giLoaded && (giLoaded->online_events || giLoaded->event_count)) {
            content->addView(section("Events"));
            addOnlineEvents();
            if (giLoaded->event_count) {
                addEventRow();
            }
        }

        content->addView(section("Extras"));
        addBool("Status overlay", &cfg.overlay, "FPS, memory and log on screen");
        addBool("Video recording", &cfg.video_capture, "Hold Capture to record. Uses 96 MiB");
        addBool("Console language", &cfg.system_language,
                "Experimental: start the game in the console's language (Korean, Chinese)");

        content->addView(section("Experimental (off by default)"));
        {
            auto c = card();
            c->addView(note("These options can affect stability. Turn them off if you see "
                            "visual glitches, slower gameplay or crashes.", 17));
            content->addView(c);
        }
        addBool("Read ahead", &cfg.romfs_read_ahead,
                "Does: serves small game file reads from a 256 KiB buffer while loading. Does "
                "not: make loading faster in our tests so far");
        addBool("Prepare small GPU pools early", &cfg.gpu_pool_premap,
                "Does: sets up small graphics memory pools before the game asks. Does not: change "
                "the picture. Uses a little more memory");
        addBool("Frame generation (LSFG, experimental)", &cfg.frame_gen,
                "Adds intermediate frames at the 30 fps limit. May cause input lag, glitches "
                "or instability. Requires shaders prepared on your PC from your own Lossless.dll.");
        content->addView(note("LSFG status: " + lsfgStatus(g, cfg.frame_gen)));

        content->addView(section("Troubleshooting (for bug reports; slows the game)"));
        addBool("Diagnostics", &cfg.diagnostics,
                "Does: writes start-up tests, GPU timings and dumps to the log. Does not: help "
                "unless you are sending a log. Heavy, pauses at dumps");
        addBool("Per-draw GPU timing", &cfg.draw_timing,
                "Times each draw in 1 of 150 frames (those run slower)");
        addBool("Glitch capture", &cfg.draw_dump_sticks,
                "Press both sticks at a glitch to save those frames. Once per start; picture "
                "freezes a few seconds");
        addLogLevel();
        addTrace("System call log", &cfg.svc_trace);
        addTrace("Service call log", &cfg.ipc_trace);
        addBootStop();
        addRetryStop();

        content->addView(section("Reset"));
        content->addView(resetCard(g));

        content->addView(section("Details"));
        content->addView(details(g));

        // Not while the game runs: its files are open.
        if (runningGame() != index) {
            content->addView(section("Remove"));
            content->addView(removeCard(index));
        }
    }

    brls::View* hero(Game& g)
    {
        auto c = card();
        auto top = row();
        top->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        auto name = text(g.displayName(), 28);
        name->setSingleLine(true);
        name->setShrink(1);
        top->addView(name);
        brls::Box* state = !g.hasInfo              ? pill("Not set up", color::bad())
                           : runningGame() == index ? pill("Running", color::warn())
                                                    : pill("Installed", color::good());
        state->setShrink(0);
        state->setMarginLeft(16);
        top->addView(state);
        c->addView(top);
        auto s = note(g.hasInfo ? "Title ID " + hex16(g.info->title_id)
                                : "game.ini missing. Upload again with sdftp.py push-game",
                      17);
        s->setMarginTop(4);
        c->addView(s);
        // The game's files on the SD card: the HOME menu counts only the
        // installed title (the runtime, a few MB).
        auto size = note("On the SD card: counting...", 17);
        size->setMarginTop(4);
        c->addView(size);
        std::string dir = g.dir();
        auto live = alive;
        brls::async([dir, live, size] {
            uint64_t bytes = folderBytes(dir);
            brls::sync([bytes, live, size] {
                if (*live) {
                    size->setText("On the SD card: " + sizeText(bytes) +
                                  " (the HOME menu shows only the installed title)");
                }
            });
        });
        return c;
    }

    void addOptionRow(uint32_t r)
    {
        settings.emplace_back();
        Setting& s = settings.back();
        char title[96];
        o2n_option_row_title(gi, &rows[r], title, sizeof(title));
        const O2nOptionRow* row = &rows[r];
        if (!row->group) {
            auto cell = new brls::BooleanCell();
            cell->init(title, o2n_option_row_choice(gi, &cfg, row) != 0, [this, row](bool on) {
                if (!o2n_option_row_set(gi, &cfg, row, on ? 1 : 0)) {
                    noRoom();
                }
                save();
            });
            s.cell = cell;
            s.refresh = [this, row, cell, &s] {
                cell->setOn(o2n_option_row_choice(gi, &cfg, row) != 0, false);
                char n[256];
                o2n_option_row_note(gi, &cfg, row, n, sizeof(n));
                setNote(s, n);
            };
        } else {
            auto cell = new brls::SelectorCell();
            cell->init(title, choices(row), o2n_option_row_choice(gi, &cfg, row), [this, row](int c) {
                if (!o2n_option_row_set(gi, &cfg, row, c)) {
                    noRoom();
                }
                save();
            });
            s.cell = cell;
            s.refresh = [this, row, cell, &s] {
                cell->setData(choices(row));
                cell->setSelection(o2n_option_row_choice(gi, &cfg, row), true);
                char n[256];
                o2n_option_row_note(gi, &cfg, row, n, sizeof(n));
                setNote(s, n);
            };
        }
        addSetting(content, s);
    }

    std::vector<std::string> choices(const O2nOptionRow* row)
    {
        std::vector<std::string> v;
        for (uint32_t c = 0; c < o2n_option_row_choices(row); c++) {
            char t[64];
            o2n_option_row_value(gi, &cfg, row, (int)c, t, sizeof(t));
            v.push_back(t);
        }
        return v;
    }

    void addFpsRow()
    {
        settings.emplace_back();
        Setting& s = settings.back();
        std::vector<std::string> v;
        for (uint32_t i = 0; i < o2n_fps_choice_count(giLoaded); i++) {
            uint32_t f = o2n_fps_choice_value(giLoaded, i);
            v.push_back(f ? std::to_string(f) + " fps" : "Off");
        }
        auto cell = new brls::SelectorCell();
        cell->init("FPS limit", v, (int)o2n_fps_choice_index(giLoaded, cfg.fps_limit),
                   [this](int i) {
                       cfg.fps_limit = o2n_fps_choice_value(giLoaded, (uint32_t)i);
                       save();
                   });
        s.cell = cell;
        s.refresh = [this, cell, &s] {
            cell->setSelection((int)o2n_fps_choice_index(giLoaded, cfg.fps_limit), true);
            setNote(s, o2n_fps_note(giLoaded, &cfg));
        };
        addSetting(content, s);
    }

    // A selector of the Graphics rows: its choices, the current one, what a
    // choice sets, its note and whether it does nothing now (warning colour).
    void addGraphicsRow(const std::string& title, std::vector<std::string> values,
                        std::function<int()> get, std::function<void(int)> set,
                        std::function<void(char*, size_t)> about, std::function<bool()> idle)
    {
        settings.emplace_back();
        Setting& s = settings.back();
        auto cell = new brls::SelectorCell();
        cell->init(title, values, get(), [this, set](int i) {
            set(i);
            save();
        });
        s.cell = cell;
        s.refresh = [cell, get, about, idle, &s] {
            cell->setSelection(get(), true);
            bool off = idle();
            cell->setDetailTextColor(off ? color::warn() : color::accent());
            char n[256];
            about(n, sizeof(n));
            setNote(s, n, off ? color::warn() : color::secondary());
        };
        addSetting(content, s);
    }

    std::vector<std::string> sizes(uint32_t first)
    {
        std::vector<std::string> v;
        O2nSize list[O2N_RENDER_SIZE_MAX];
        uint32_t n = o2n_render_sizes(gi, list, O2N_RENDER_SIZE_MAX);
        for (uint32_t i = first; i < n; i++) {
            char t[16];
            o2n_size_text(gi, i, t, sizeof(t));
            v.push_back(t);
        }
        return v;
    }

    void addRenderRow()
    {
        addGraphicsRow(
            "Render resolution", sizes(0), [this] { return (int)o2n_render_choice(gi, &cfg); },
            [this](int i) { o2n_render_set(gi, &cfg, (uint32_t)i); },
            [this](char* n, size_t sz) { o2n_render_note(gi, &cfg, n, sz); },
            [] { return false; });
    }

    void addUpscaleRow()
    {
        std::vector<std::string> v;
        for (uint32_t i = 0; i < o2n_upscale_choices(gi); i++) {
            char t[64];
            o2n_upscale_value(gi, i, t, sizeof(t));
            v.push_back(t);
        }
        addGraphicsRow(
            "Upscaling", v, [this] { return (int)o2n_upscale_choice(gi, &cfg); },
            [this](int i) { o2n_upscale_set(gi, &cfg, (uint32_t)i); },
            [this](char* n, size_t sz) { o2n_upscale_note(gi, &cfg, n, sz); },
            [this] { return o2n_upscale_inactive(gi, &cfg); });
    }

    // A toggle: when on but idle, only its note takes the warning colour
    // (the cell's own on/off text sets its colour after each toggle).
    void addDynamicRow()
    {
        settings.emplace_back();
        Setting& s = settings.back();
        auto cell = new brls::BooleanCell();
        cell->init("Dynamic resolution", cfg.dynamic, [this](bool on) {
            cfg.dynamic = on;
            save();
        });
        s.cell = cell;
        s.refresh = [this, cell, &s] {
            cell->setOn(cfg.dynamic, false);
            char n[256];
            o2n_dynamic_note(gi, &cfg, n, sizeof(n));
            setNote(s, n, o2n_dynamic_inactive(gi, &cfg) ? color::warn() : color::secondary());
        };
        addSetting(content, s);
    }

    void addFloorRow()
    {
        addGraphicsRow(
            "Lowest resolution", sizes(1), [this] { return (int)o2n_floor_choice(gi, &cfg); },
            [this](int i) { o2n_floor_set(gi, &cfg, (uint32_t)i); },
            [this](char* n, size_t sz) { o2n_floor_note(gi, &cfg, n, sz); },
            [this] { return o2n_floor_inactive(gi, &cfg); });
    }

    void addTextureRow()
    {
        std::vector<std::string> v;
        for (uint32_t i = 0; i < o2n_texture_choices(); i++) {
            char t[16];
            o2n_texture_value(i, t, sizeof(t));
            v.push_back(t);
        }
        addGraphicsRow(
            "Texture size", v, [this] { return (int)o2n_texture_choice(&cfg); },
            [this](int i) { o2n_texture_set(&cfg, (uint32_t)i); },
            [this](char* n, size_t sz) { o2n_texture_note(&cfg, n, sz); },
            [] { return false; });
    }

    void addBool(const std::string& title, bool* value, const std::string& about)
    {
        settings.emplace_back();
        Setting& s = settings.back();
        auto cell = new brls::BooleanCell();
        cell->init(title, *value, [this, value](bool on) {
            *value = on;
            save();
        });
        s.cell = cell;
        s.refresh = [cell, value, about, &s] {
            cell->setOn(*value, false);
            setNote(s, about);
        };
        addSetting(content, s);
    }

    void addSelector(const std::string& title, std::vector<std::string> values,
                     std::function<int()> get, std::function<void(int)> set,
                     std::function<std::string()> about)
    {
        settings.emplace_back();
        Setting& s = settings.back();
        auto cell = new brls::SelectorCell();
        cell->init(title, values, get(), [this, set](int i) {
            set(i);
            save();
        });
        s.cell = cell;
        s.refresh = [cell, get, about, &s] {
            cell->setSelection(get(), true);
            setNote(s, about());
        };
        addSetting(content, s);
    }

    void addFourthCore()
    {
        addSelector("4th CPU core", FOURTH_CORE,
                    [this] {
                        for (int i = 0; i < (int)FOURTH_CORE.size(); i++) {
                            if (FOURTH_CORE_VALUE[i] == cfg.fourth_core) {
                                return i;
                            }
                        }
                        return 0;
                    },
                    [this](int i) {
                        cfg.fourth_core = FOURTH_CORE_VALUE[i];
                        cfg.fourth_core_set = true;
                    },
                    [] {
                        return std::string(
                            "Does: lets part of the game use the console's 4th CPU core, which a "
                            "Switch 1 game normally cannot. Runtime: the graphics helper only. "
                            "Runtime + game: also game threads that ask for it. Does not: change "
                            "clock speeds");
                    });
    }

    // online_events_set marks the player's own choice, so a later game.ini
    // default does not replace it (o2n_config_game_defaults).
    void addOnlineEvents()
    {
        settings.emplace_back();
        Setting& s = settings.back();
        auto cell = new brls::BooleanCell();
        cell->init("Online events", cfg.online_events, [this](bool on) {
            cfg.online_events = on;
            cfg.online_events_set = true;
            save();
        });
        s.cell = cell;
        s.refresh = [this, cell, &s] {
            cell->setOn(cfg.online_events, false);
            setNote(s, "The game sees a network and a checked clock; needed for online events and self-hosted Cloud Islands");
        };
        addSetting(content, s);
    }

    static std::string dateText(uint32_t d)
    {
        char b[16];
        snprintf(b, sizeof(b), "%04u-%02u-%02u", (unsigned)(d / 10000), (unsigned)(d / 100 % 100),
                 (unsigned)(d % 100));
        return b;
    }

    // Real time, then each event the game.ini lists; picking one sets the
    // clock the game sees to noon of its first day (clock_date). A date
    // set by hand that is no event's first day shows as its own entry.
    void addEventRow()
    {
        std::vector<std::string> v = {"Real time"};
        for (uint32_t k = 0; k < giLoaded->event_count; k++) {
            v.push_back(std::string(giLoaded->event_label[k]) + " (" +
                        dateText(giLoaded->event_start[k]) + ")");
        }
        bool other = cfg.clock_date != 0;
        for (uint32_t k = 0; k < giLoaded->event_count; k++) {
            other &= giLoaded->event_start[k] != cfg.clock_date;
        }
        uint32_t manual = cfg.clock_date;
        if (other) {
            v.push_back("Date " + dateText(manual));
        }
        addSelector("Event", v,
                    [this, other] {
                        if (cfg.clock_date == 0) {
                            return 0;
                        }
                        for (uint32_t k = 0; k < giLoaded->event_count; k++) {
                            if (giLoaded->event_start[k] == cfg.clock_date) {
                                return (int)k + 1;
                            }
                        }
                        return other ? (int)giLoaded->event_count + 1 : 0;
                    },
                    [this, manual](int i) {
                        if (i == 0) {
                            cfg.clock_date = 0;
                        } else if ((uint32_t)i <= giLoaded->event_count) {
                            cfg.clock_date = giLoaded->event_start[i - 1];
                        } else {
                            cfg.clock_date = manual;
                        }
                    },
                    [this] {
                        if (cfg.clock_date == 0) {
                            return std::string("The console's own date and time");
                        }
                        return "The game's clock starts at noon of " + dateText(cfg.clock_date) +
                               " and runs on from there";
                    });
    }

    void addLogLevel()
    {
        /* The list starts with Off (O2N_LOG_OFF, -1). */
        const std::string dir = games()[index].dir();
        addSelector("Log detail", LOG_LEVELS, [this] { return cfg.log_level + 1; },
                    [this](int i) { cfg.log_level = i - 1; },
                    [this, dir] {
                        /* The runtime logs at Normal anyway while the game's
                           Testing features switch is on (o2n_mods_want_log). */
                        if (cfg.log_level < O2N_LOG_INFO && testingOn(dir)) {
                            return std::string("Normal while Testing features is on in the game");
                        }
                        return std::string("Off writes no logs");
                    });
    }

    void addTrace(const std::string& title, O2nTraceMode* mode)
    {
        std::vector<std::string> v;
        for (int m = 0; m < 3; m++) {
            v.push_back(titleCase(o2n_trace_name((O2nTraceMode)m)));
        }
        addSelector(title, v, [mode] { return (int)*mode; },
                    [mode](int i) { *mode = (O2nTraceMode)i; },
                    [] {
                        return std::string("First: each call once + failures. All: every call "
                                           "(slow)");
                    });
    }

    void addBootStop()
    {
        addSelector("Start mode", START_MODES, [this] { return (int)cfg.boot_stop; },
                    [this](int i) { cfg.boot_stop = (O2nBootStop)i; },
                    [] { return std::string(); });
    }

    void addRetryStop()
    {
        std::vector<std::string> v;
        for (uint32_t i = 0; i < o2n_retry_choice_count(); i++) {
            uint32_t n = o2n_retry_choice_value(i);
            v.push_back(n ? "After " + std::to_string(n) : "Off");
        }
        addSelector("Stop on repeated errors", v,
                    [this] { return (int)o2n_retry_choice_index(cfg.retry_stop); },
                    [this](int i) { cfg.retry_stop = o2n_retry_choice_value((uint32_t)i); },
                    [this] {
                        return std::string(cfg.retry_stop
                                               ? "Ends the game after this many failures in a row"
                                               : "");
                    });
    }

    // The game's mods.ini has "testing = on" (Pokopia's Testing features
    // switch; other games have no such line). Same reading as the mod's
    // settings::file_bool: on, true or 1; the last line wins.
    static bool testingOn(const std::string& dir)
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
    static std::string langpackLine(std::string dir, const std::string& romfs)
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

    brls::View* details(Game& g)
    {
        auto c = card();
        char err[160];
        static O2nDump d;
        std::string lines = "Folder: " + g.folder;
        if (o2n_dump_discover(g.dir().c_str(), &d, err, sizeof(err)) != 0) {
            lines += std::string("\nGame files: ") + err;
        } else {
            lines += "\nExeFS version " + std::to_string(d.exefs_version) + ", RomFS " +
                     (d.romfs[0] ? "found" : "missing") + "\nModules:";
            for (uint32_t k = 0; k < d.module_count; k++) {
                lines += std::string(" ") + d.modules[k];
            }
            std::string np = std::string(d.exefs) + "/main.npdm";
            static uint8_t buf[0x4000];
            FILE* f = std::fopen(np.c_str(), "rb");
            size_t n = f ? std::fread(buf, 1, sizeof(buf), f) : 0;
            if (f) {
                std::fclose(f);
            }
            O2nNpdm npdm;
            if (n && o2n_npdm_parse(buf, n, &npdm, err, sizeof(err)) == 0) {
                char t[200];
                std::snprintf(t, sizeof(t),
                              "\nMade for %s. Main thread: priority %u, core %u, stack 0x%x",
                              npdm.switch2 ? "Switch 2" : "Switch 1", npdm.main_priority,
                              npdm.main_core, npdm.main_stack_size);
                lines += t;
            } else {
                lines += std::string("\nmain.npdm: ") + (n ? err : "cannot read");
            }
            lines += "\n" + langpackLine(g.dir() + "/" + O2N_LANGPACK_DIR, d.romfs);
        }
        c->addView(note(lines, 17));
        return c;
    }

    // Every setting of the game back to its default: its settings.ini is
    // deleted, so it starts as after a fresh install (o2n_config_reset).
    brls::View* resetCard(Game& g)
    {
        auto c = card();
        c->addView(note("Every setting above back to its default", 17));
        auto buttons = row();
        buttons->setMarginTop(14);
        auto b = button("Reset to defaults", ButtonKind::Plain, [this, name = g.displayName()] {
            confirm(
                "Reset all settings of " + name + " to their defaults?", "Reset",
                [this] {
                    if (!o2n_config_reset(&cfg, giLoaded, path.c_str())) {
                        alert("Couldn't reset", "Could not delete " + path + ".");
                        return;
                    }
                    refreshAll();
                    toast("Settings reset");
                },
                true);
        });
        b->setWidth(240);
        buttons->addView(b);
        c->addView(buttons);
        return c;
    }

    void noRoom()
    {
        alert("Too many options", "settings.ini holds at most " + std::to_string(O2N_OPTION_MAX) +
                                      " option choices.");
    }

};
}

brls::View* makeGameTab(int index)
{
    return new GameTab(index);
}
}
