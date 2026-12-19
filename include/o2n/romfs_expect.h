/* What a game data (RomFS) folder on the card should hold, so a copy that
   stopped part way is caught before the game starts.

   scripts/sdftp.py push-romfs writes <romfs folder>.o2n-expect beside the
   folder, BEFORE it copies the files (smallest first), counted from the
   user's own dump on the PC:
       # PKP2NX: what the romfs folder beside this file should hold
       files <count of files; a file in parts counts once>
       bytes <their sizes added up>
   The launcher counts the folder on the card at start; fewer files or fewer
   bytes than that stops the start with a message, instead of the game
   closing itself when it misses a file. No such file (a copy by hand, or an
   older PC app) means no check. A packed RomFS has its own guard (its index
   is copied last), so it is not checked here. */
#ifndef O2N_ROMFS_EXPECT_H
#define O2N_ROMFS_EXPECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_ROMFS_EXPECT_SUFFIX ".o2n-expect"

/* Reads "files N" and "bytes N" lines ('#' lines and blank lines skipped, other
   lines ignored). 0 when both were found, else -1. */
int o2n_romfs_expect_parse(const char *text, size_t len, uint32_t *files, uint64_t *bytes);

/* Counts the files under dir and their bytes as the runtime serves them: a
   folder <name>.o2n-parts is one file of its parts' summed size. 0, or -1 when
   dir or a folder in it cannot be listed. */
int o2n_romfs_tally(const char *dir, uint32_t *files, uint64_t *bytes);

/* The check above for the romfs folder dir. True when there is nothing to
   check or the folder holds at least what the file says; false with a short
   message for the player in msg. */
bool o2n_romfs_expect_check(const char *dir, char *msg, size_t msgsz);

#ifdef __cplusplus
}
#endif

#endif
