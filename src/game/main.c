/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What runs when an installed game title is started. The game on the SD card
 * that belongs to this title is the one whose game.ini has our program ID; it
 * is booted right away, without a menu. Only when it cannot start does this
 * put anything on the screen: a text console with the reason. */

#include <switch.h>

/* files on the card */
#include <dirent.h>
#include <sys/stat.h>

#include <stdio.h>
#include <string.h>

#include "o2n/version.h" /* O2N_VERSION */
#include "o2n/util.h"    /* o2n_strlcpy */
#include "o2n/log.h"     /* log level and folder */
#include "o2n/loader.h"  /* our own image */
#include "o2n/config.h"  /* profile and settings */
#include "o2n/boot.h"    /* o2n_boot */

/* the runtime's notes about the launching thread and our own code */
extern uint64_t g_o2n_launcher_tid;
extern uint64_t g_o2n_self_start;
extern uint64_t g_o2n_self_end;

/* ---- the text console ---- */

static bool console_up;

static void close_console(void)
{
    if (console_up) {
        consoleExit(NULL);
        console_up = false;
    }
}

/* The boot's progress lines, cut to the console's width. */
static void boot_line(const char *text, size_t len)
{
    if (console_up) {
        printf("%.*s\n", (int)(len < 80u ? len : 79u), text);
        consoleUpdate(NULL);
    }
}

static void wait_for_button(void)
{
    PadState input;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&input);
    while (appletMainLoop()) {
        padUpdate(&input);
        if (padGetButtonsDown(&input))
            return;
        svcSleepThread(16000000ULL); /* one frame */
    }
}

/* A screen with a title, a message and where the log is, until a button. */
static void tell_player(const char *title, const char *message)
{
    if (!console_up) {
        consoleInit(NULL);
        console_up = true;
    }
    consoleClear();
    printf("%s\n==============================================================================\n",
           title);
    printf("%s\n\nLog: %s/last.log\n\nPress any button to close.\n", message, o2n_log_dir());
    consoleUpdate(NULL);

    wait_for_button();
    close_console();
}

/* ---- finding the game ---- */

/* Looks through the game folders for the profile with this title ID. On
   success the folder's name is in folder and its profile in *profile. */
static bool find_game(uint64_t title_id, O2nGameInfo *profile, char *folder, size_t cap)
{
    bool found = false;
    DIR *games = opendir(O2N_GAMES_DIR);
    if (!games)
        return found;

    for (const struct dirent *item; !found && (item = readdir(games)) != NULL;) {
        const char *name = item->d_name;
        if (name[0] == '.') /* hidden, "." and ".." */
            continue;
        char ini[O2N_PATH_MAX];
        snprintf(ini, sizeof ini, "%s/%s/%s", O2N_GAMES_DIR, name, O2N_GAME_INFO_NAME);
        found = o2n_game_info_load(profile, ini) && profile->title_id == title_id;
        if (found)
            o2n_strlcpy(folder, name, cap);
    }
    closedir(games);
    return found;
}

static void report_no_game(uint64_t title_id)
{
    char message[400];
    snprintf(message, sizeof message,
             "No game files for this title (program ID %016lx).\n\n"
             "No folder in %s has a %s with that title_id.\n"
             "Upload the game with: scripts/sdftp.py push-game <profile>",
             (unsigned long)title_id, O2N_GAMES_DIR, O2N_GAME_INFO_NAME);
    tell_player("PKP2NX " O2N_VERSION, message);
}

/* ---- start ---- */

/* Runs the game. Returns only if the game was never entered, after saying why. */
static void start_game(const char *folder, const O2nGameInfo *profile)
{
    /* the player's settings, with the profile's values where unset */
    O2nConfig settings;
    char path[O2N_PATH_MAX];
    snprintf(path, sizeof path, "%s/%s/%s", O2N_GAMES_DIR, folder, O2N_SETTINGS_NAME);
    o2n_config_load(&settings, path);
    o2n_config_game_defaults(&settings, profile);
    o2n_log_set_level(settings.log_level);

    O2nBootHooks screen = {.print = boot_line, .release_display = close_console};
    char why[256];
    const int result = o2n_boot(&settings, profile, folder, &screen, why, sizeof why);

    /* back here: something failed, or boot_stop said to end early */
    char title[200], message[400];
    snprintf(title, sizeof title, "%s - PKP2NX %s",
             profile->name[0] ? profile->name : folder, O2N_VERSION);
    if (result)
        snprintf(message, sizeof message, "The game could not start:\n%s", why);
    else
        snprintf(message, sizeof message,
                 "Stopped before the game, as set (boot_stop = %s).\n"
                 "Change it in the PKP2NX settings app.",
                 o2n_stop_name(settings.boot_stop));
    tell_player(title, message);
}

int main(int argc, char **argv)
{
    (void)argc, (void)argv;

    svcGetThreadId(&g_o2n_launcher_tid, CUR_THREAD_HANDLE);
    o2n_loader_launcher_image(&g_o2n_self_start, &g_o2n_self_end);

    /* moves the folder of an older version; no file may be open before */
    o2n_sd_move();
    mkdir(O2N_SD_ROOT, 0777);
    mkdir(O2N_GAMES_DIR, 0777);
    mkdir(O2N_LOG_DIR, 0777);

    u64 title_id = 0;
    svcGetInfo(&title_id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);

    static O2nGameInfo profile; /* too big for the stack */
    char folder[O2N_NAME_MAX];
    if (find_game(title_id, &profile, folder, sizeof folder))
        start_game(folder, &profile);
    else
        report_no_game(title_id);
    return 0;
}
