/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch.h>

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "o2n/boot.h"
#include "o2n/config.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/util.h"
#include "o2n/version.h"

/*
 * Main of an installed game title. It looks for the game folder on the SD card whose game.ini names
 * this title's program ID and starts it. There is no menu: the screen is used only to say why a
 * game did not start.
 */

extern uint64_t g_o2n_launcher_tid;
extern uint64_t g_o2n_self_start;
extern uint64_t g_o2n_self_end;

static bool s_console_active;

static void console_put_line(const char *text, size_t len)
{
    if (!s_console_active) {
        return;
    }
    int capped = (len > 79u) ? 79 : (int)len;
    printf("%.*s\n", capped, text);
    consoleUpdate(NULL);
}

static void console_shutdown(void)
{
    if (!s_console_active) {
        return;
    }
    consoleExit(NULL);
    s_console_active = false;
}

static void show_notice_and_wait(const char *heading, const char *body)
{
    if (!s_console_active) {
        consoleInit(NULL);
        s_console_active = true;
    }
    consoleClear();
    printf("%s\n", heading);
    printf("==============================================================================\n");
    printf("%s\n\n", body);
    printf("Log: %s/last.log\n\nPress any button to close.\n", o2n_log_dir());
    consoleUpdate(NULL);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) != 0) {
            break;
        }
        svcSleepThread(16000000ULL);
    }
    console_shutdown();
}

static bool locate_game_folder(uint64_t program_id, char *out_name, size_t out_cap,
                               O2nGameInfo *info)
{
    DIR *dir = opendir(O2N_GAMES_DIR);
    if (!dir) {
        return false;
    }
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.') {
            continue;
        }
        char ini_path[O2N_PATH_MAX];
        snprintf(ini_path, sizeof(ini_path), "%s/%s/%s",
                 O2N_GAMES_DIR, ent->d_name, O2N_GAME_INFO_NAME);
        if (o2n_game_info_load(info, ini_path) && info->title_id == program_id) {
            o2n_strlcpy(out_name, ent->d_name, out_cap);
            closedir(dir);
            return true;
        }
    }
    closedir(dir);
    return false;
}

static void ensure_base_dirs(void)
{
    mkdir(O2N_SD_ROOT, 0777);
    mkdir(O2N_GAMES_DIR, 0777);
    mkdir(O2N_LOG_DIR, 0777);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    svcGetThreadId(&g_o2n_launcher_tid, CUR_THREAD_HANDLE);
    o2n_loader_launcher_image(&g_o2n_self_start, &g_o2n_self_end);
    o2n_sd_move(); /* first: nothing on the card may be open yet */
    ensure_base_dirs();

    u64 program_id = 0;
    svcGetInfo(&program_id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);

    static O2nGameInfo s_game; /* too large for this stack */
    char folder[O2N_NAME_MAX];
    if (!locate_game_folder(program_id, folder, sizeof(folder), &s_game)) {
        char body[400];
        snprintf(body, sizeof(body),
                 "No game files for this title (program ID %016lx).\n\n"
                 "No folder in %s has a %s with that title_id.\n"
                 "Upload the game with: scripts/sdftp.py push-game <profile>",
                 (unsigned long)program_id, O2N_GAMES_DIR, O2N_GAME_INFO_NAME);
        show_notice_and_wait("PKP2NX " O2N_VERSION, body);
        return 0;
    }

    char cfg_path[O2N_PATH_MAX];
    snprintf(cfg_path, sizeof(cfg_path), "%s/%s/%s",
             O2N_GAMES_DIR, folder, O2N_SETTINGS_NAME);
    O2nConfig cfg;
    o2n_config_load(&cfg, cfg_path);
    o2n_config_game_defaults(&cfg, &s_game);
    o2n_log_set_level(cfg.log_level);

    char err_msg[256];
    O2nBootHooks hooks = {
        .print = console_put_line,
        .release_display = console_shutdown,
    };
    int status = o2n_boot(&cfg, &s_game, folder, &hooks, err_msg, sizeof(err_msg));

    /* Reached only when the game was not entered. */
    const char *label = s_game.name[0] ? s_game.name : folder;
    char heading[200];
    char body[400];
    snprintf(heading, sizeof(heading), "%s - PKP2NX %s", label, O2N_VERSION);
    if (status != 0) {
        snprintf(body, sizeof(body), "The game could not start:\n%s", err_msg);
    } else {
        snprintf(body, sizeof(body),
                 "Stopped before the game, as set (boot_stop = %s).\n"
                 "Change it in the PKP2NX settings app.",
                 o2n_stop_name(cfg.boot_stop));
    }
    show_notice_and_wait(heading, body);
    return 0;
}
