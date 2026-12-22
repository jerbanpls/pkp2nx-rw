#pragma once

/*
 * Mystery Gift from the user's own gift files (src/common/gift.c).
 *
 * The game reads its gifts from the delivery cache (nn::bcat): a directory
 * (Pokopia 3.0.0 opens "normal") of up to 100 files that it lists, opens and
 * reads whole. PKP2NX ships no gift files. With Online events on, the files a
 * user puts in <game folder>/gifts/<directory>/<file> are read once at boot
 * (boot.c) into this store, and the replaced nn::bcat calls (s2only.c) serve
 * them read-only from memory: game threads never touch the SD card.
 *
 * Game-thread code: no libc and no FP/SIMD registers (app/Makefile). Plain C,
 * so the host test (tests/gift_cache.c) builds it as it is.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_GIFT_NAME 32            /* nn::bcat DirectoryName / FileName: 31 characters and a NUL */
#define O2N_GIFT_MAX_DIRS 8
#define O2N_GIFT_MAX_FILES 100      /* per directory: the game reads up to 100 entries */
#define O2N_GIFT_MAX_FILE (1u << 20) /* one file */
#define O2N_GIFT_MAX_TOTAL (4u << 20) /* every file together */

/* nn::bcat::DeliveryCacheDirectoryEntry: 0x38 bytes. */
typedef struct {
    char name[O2N_GIFT_NAME];
    int64_t size;
    uint8_t digest[16]; /* MD5 of the file */
} O2nGiftEntry;
_Static_assert(sizeof(O2nGiftEntry) == 0x38, "DeliveryCacheDirectoryEntry is 0x38 bytes");

typedef struct {
    O2nGiftEntry entry;
    const uint8_t *data; /* entry.size bytes; NULL for an empty file */
} O2nGiftFile;

typedef struct {
    char name[O2N_GIFT_NAME];
    int count;
    O2nGiftFile file[O2N_GIFT_MAX_FILES];
    uint8_t order[O2N_GIFT_MAX_FILES]; /* file indexes sorted by name (byte order) */
} O2nGiftDir;

typedef struct {
    int dirs;
    int files;
    uint64_t bytes;
    O2nGiftDir dir[O2N_GIFT_MAX_DIRS];
} O2nGiftCache;

/* The delivery cache's name rule: 1 to 31 characters from A-Z a-z 0-9 _ - .,
   and no "..". Anything else is refused before it names a file. */
bool o2n_gift_name_ok(const char *s);
/* The same for a fixed 32-byte name field: it must hold a NUL. */
bool o2n_gift_field_ok(const char name[O2N_GIFT_NAME]);

void o2n_gift_md5(const uint8_t *data, size_t n, uint8_t out[16]);

/* Adds one file (boot only). The data is kept, not copied. 0 on success; -1
   for a bad name, a duplicate, a full directory or store, or too many bytes. */
int o2n_gift_add(O2nGiftCache *c, const char *dir, const char *file, const uint8_t *data,
                 uint64_t size);

const O2nGiftDir *o2n_gift_dir(const O2nGiftCache *c, const char *name);
const O2nGiftFile *o2n_gift_file(const O2nGiftCache *c, const char *dir, const char *file);
/* "dir/file" (DeliveryCacheFile::Open by path), each part checked. */
bool o2n_gift_split(const char *path, char dir[O2N_GIFT_NAME], char file[O2N_GIFT_NAME]);
/* Up to max entries of a directory, in name order; returns how many. */
int o2n_gift_list(const O2nGiftDir *d, O2nGiftEntry *out, int max);
/* Copies from offset (clamped at the end of the file); returns the bytes copied. */
uint64_t o2n_gift_read(const O2nGiftFile *f, int64_t offset, void *buf, uint64_t size);

/* The store the runtime serves (filled at boot, read-only after). */
O2nGiftCache *o2n_gift_cache(void);
