/* See o2n/romfs_expect.h. Plain stdio and dirent, so it runs on the PC in tests too. */
#include <o2n/romfs_expect.h>

#include <o2n/romfs.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define EXPECT_PATH_MAX 1024
#define EXPECT_FILE_MAX 4096

static bool read_u64(const char *s, const char *end, uint64_t *out)
{
    uint64_t v = 0;
    const char *p = s;
    while (p < end && (*p == ' ' || *p == '\t')) {
        p++;
    }
    const char *digits = p;
    while (p < end && *p >= '0' && *p <= '9') {
        if (v > (UINT64_MAX - 9) / 10) {
            return false;
        }
        v = v * 10 + (uint64_t)(*p - '0');
        p++;
    }
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) {
        p++;
    }
    if (p == digits || p != end) {
        return false;
    }
    *out = v;
    return true;
}

int o2n_romfs_expect_parse(const char *text, size_t len, uint32_t *files, uint64_t *bytes)
{
    bool have_files = false, have_bytes = false;
    const char *p = text, *end = text + len;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        const char *le = eol ? eol : end;
        size_t n = (size_t)(le - p);
        uint64_t v;
        if (n > 6 && memcmp(p, "files ", 6) == 0 && read_u64(p + 6, le, &v) && v <= UINT32_MAX) {
            *files = (uint32_t)v;
            have_files = true;
        } else if (n > 6 && memcmp(p, "bytes ", 6) == 0 && read_u64(p + 6, le, &v)) {
            *bytes = v;
            have_bytes = true;
        }
        p = eol ? eol + 1 : end;
    }
    return have_files && have_bytes ? 0 : -1;
}

static int tally_dir(const char *path, int depth, uint32_t *files, uint64_t *bytes)
{
    if (depth > 64) {
        return -1;
    }
    DIR *d = opendir(path);
    if (!d) {
        return -1;
    }
    int rc = 0;
    struct dirent *de;
    while (rc == 0 && (de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            continue;
        }
        char full[EXPECT_PATH_MAX];
        int fl = snprintf(full, sizeof(full), "%s/%s", path, de->d_name);
        struct stat st;
        if (fl < 0 || (size_t)fl >= sizeof(full) || stat(full, &st) != 0) {
            rc = -1;
            break;
        }
        if (S_ISDIR(st.st_mode) && o2n_romfs_parts_suffix(de->d_name)) {
            /* One file in parts: count it once, add up the parts there are. */
            uint32_t ignored = 0;
            uint64_t sum = 0;
            rc = tally_dir(full, depth + 1, &ignored, &sum);
            *files += 1;
            *bytes += sum;
        } else if (S_ISDIR(st.st_mode)) {
            rc = tally_dir(full, depth + 1, files, bytes);
        } else if (S_ISREG(st.st_mode)) {
            *files += 1;
            *bytes += (uint64_t)st.st_size;
        }
    }
    closedir(d);
    return rc;
}

int o2n_romfs_tally(const char *dir, uint32_t *files, uint64_t *bytes)
{
    *files = 0;
    *bytes = 0;
    return tally_dir(dir, 0, files, bytes);
}

/* Size in tenths of a GB (10^9 bytes, as file managers show it). */
static void gb(char *out, size_t cap, uint64_t b)
{
    uint64_t t = (b + 50000000ull) / 100000000ull;
    snprintf(out, cap, "%lu.%lu", (unsigned long)(t / 10), (unsigned long)(t % 10));
}

bool o2n_romfs_expect_check(const char *dir, char *msg, size_t msgsz)
{
    if (msgsz) {
        msg[0] = 0;
    }
    if (!dir || !dir[0]) {
        return true;
    }
    char path[EXPECT_PATH_MAX];
    struct stat st;
    /* The packed form has its own guard (o2n/romfs.h). */
    int pl = snprintf(path, sizeof(path), "%s%s/%s", dir, O2N_ROMFS_PACK_SUFFIX,
                      O2N_ROMFS_PACK_INDEX);
    if (pl > 0 && (size_t)pl < sizeof(path) && stat(path, &st) == 0) {
        return true;
    }
    pl = snprintf(path, sizeof(path), "%s%s", dir, O2N_ROMFS_EXPECT_SUFFIX);
    if (pl < 0 || (size_t)pl >= sizeof(path)) {
        return true;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        return true; /* copied by hand or by an older PC app: nothing to compare */
    }
    char text[EXPECT_FILE_MAX];
    size_t len = fread(text, 1, sizeof(text), f);
    fclose(f);
    uint32_t want_files = 0, have_files = 0;
    uint64_t want_bytes = 0, have_bytes = 0;
    if (o2n_romfs_expect_parse(text, len, &want_files, &want_bytes) != 0) {
        return true; /* unreadable: never block the game on our own file */
    }
    bool listed = o2n_romfs_tally(dir, &have_files, &have_bytes) == 0;
    if (listed && have_files >= want_files && have_bytes >= want_bytes) {
        return true;
    }
    char hg[24], wg[24];
    gb(hg, sizeof(hg), have_bytes);
    gb(wg, sizeof(wg), want_bytes);
    if (!listed && have_files == 0) {
        snprintf(msg, msgsz,
                 "The game files are missing from the SD card (no romfs folder; %u files, "
                 "%s GB expected).\nCopy the game again with Copy to the console in the "
                 "PKP2NX app on your PC.",
                 (unsigned)want_files, wg);
    } else {
        snprintf(msg, msgsz,
                 "The game files on the SD card are incomplete: %u of %u files, %s of %s GB.\n"
                 "Copy the game again with Copy to the console in the PKP2NX app on your PC.",
                 (unsigned)have_files, (unsigned)want_files, hg, wg);
    }
    return false;
}
