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
#include "o2n/crash.h"   /* which thread this is */
#include "o2n/gate.h"    /* g_o2n_self */

/* ---- the text console ---- */

static PrintConsole *screen; /* NULL: not on */

static void close_console(void)
{
    if (screen) {
        consoleExit(screen);
        screen = NULL;
    }
}

/* The boot's progress lines, cut to the console's width. */
static void boot_line(const char *text, size_t len)
{
    if (screen) {
        printf("%.*s\n", (int)(len < 80u ? len : 79u), text);
        consoleUpdate(screen);
    }
}

static void wait_for_button(void)
{
    PadState input;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&input);
    while (appletMainLoop()) { /* also over when HOME closes it */
        padUpdate(&input);
        if (padGetButtonsDown(&input))
            return;
        svcSleepThread(16000000ULL); /* one frame */
    }
}

/* Text for the console of 80 x 45 characters: away from the edges, broken only
   between words, an empty row after each, as its letters fill their rows. */
static void write_text(const char *text)
{
    enum { MARGIN = 3, WIDTH = 74 };
    while (*text) {
        const size_t line = strcspn(text, "\n");
        size_t take = line;
        if (line > WIDTH) {
            take = WIDTH;
            while (take && text[take] != ' ')
                take--;
            if (!take) /* one long word, such as a path */
                take = WIDTH;
        }
        if (take)
            printf("%*s%.*s\n", MARGIN, "", (int)take, text);
        printf("\n");
        text += take;
        text += *text == ' ' || *text == '\n';
    }
}

/* A screen with a title, a message and where the log is, until a button. */
static void tell_player(const char *title, const char *message)
{
    if (!screen)
        screen = consoleInit(NULL);
    if (!screen) /* no graphics; the settings app has the reason, in the run's summary */
        return;
    consoleClear();
    printf("\n\n");
    write_text(title);
    write_text("--------------------------------------------------------------------------");
    char log[O2N_PATH_MAX];
    o2n_log_path(log, sizeof log, "last.log");
    write_text(message);
    printf("\n");
    write_text("Press any button to close.");
    write_text("What happened is also in this file on the SD card:");
    write_text(log);
    consoleUpdate(screen);
    wait_for_button();
    close_console();
}

/* ---- finding the game ---- */

/* Whether a folder of the games folder is that of the title; its profile is in
   *profile then. */
static bool has_title(const char *folder, uint64_t title_id, O2nGameInfo *profile)
{
    if (folder[0] == '.') /* hidden, "." and ".." */
        return false;
    char ini[O2N_PATH_MAX];
    snprintf(ini, sizeof ini, "%s/%s/%s", O2N_GAMES_DIR, folder, O2N_GAME_INFO_NAME);
    const uint64_t of = o2n_profile_load(profile, ini); /* 0: a profile that cannot be used */
    return of && of == title_id;
}

/* The name of the title's folder goes to folder. */
static bool find_game(uint64_t title_id, O2nGameInfo *profile, char *folder, size_t cap)
{
    DIR *games = opendir(O2N_GAMES_DIR);
    if (!games)
        return false;

    const struct dirent *item = readdir(games);
    while (item && !has_title(item->d_name, title_id, profile))
        item = readdir(games);
    if (item)
        o2n_strlcpy(folder, item->d_name, cap);
    closedir(games);
    return item != NULL;
}

static void report_no_game(uint64_t title_id)
{
    char message[400];
    snprintf(message, sizeof message,
             "The game's files are not on the SD card.\n"
             "Copy the game with Copy to the console in the PKP2NX app on your PC.\n"
             "(No folder in %s has a %s with title_id %016lx.)",
             O2N_GAMES_DIR, O2N_GAME_INFO_NAME, (unsigned long)title_id);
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

    const O2nBootJob job = {
        .cfg = &settings,
        .gi = profile,
        .game = folder,
        .hooks = {.print = boot_line, .release_display = close_console},
    };
    char why[256];
    const int result = o2n_boot(&job, why, sizeof why);

    /* back here: something failed, or boot_stop said to end early */
    char title[300], message[400];
    snprintf(title, sizeof title, "%s - PKP2NX %s",
             profile->name[0] ? profile->name : folder, O2N_VERSION);
    if (result)
        snprintf(message, sizeof message, "The game could not start:\n%s", why);
    else
        snprintf(message, sizeof message,
                 "The start was ended on purpose: boot_stop is set to %s.\n"
                 "Change it in the PKP2NX settings app.",
                 o2n_setting_word(O2N_WORDS_BOOT_STOP, settings.boot_stop));
    tell_player(title, message);
}

/* What crash.c and the gate need to tell the runtime from the game. */
static void note_own_side(void)
{
    o2n_launcher_thread_note();
    o2n_loader_own_image(&g_o2n_self);
}

/* Each lies in the one before. Most often they are there already. */
static void make_folders(void)
{
    const char *const folders[] = {O2N_SD_ROOT, O2N_GAMES_DIR, O2N_LOG_DIR};
    for (size_t i = 0; i < sizeof folders / sizeof folders[0]; i++)
        mkdir(folders[i], 0777);
}

int main(void)
{
    note_own_side(); /* first of all: a crash before it would be taken for the game's */
    o2n_sd_move(); /* an older version's folder; no file may be open before */
    make_folders();

    u64 title_id = 0;
    svcGetInfo(&title_id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);

    static O2nGameInfo profile; /* too big for the stack */
    char folder[256]; /* any name the card can have */
    if (find_game(title_id, &profile, folder, sizeof folder))
        start_game(folder, &profile);
    else
        report_no_game(title_id);
    return 0;
}
