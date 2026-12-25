// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "o2n/wholefile.h"

#include <errno.h>
#include <unistd.h>

#include "o2n/config.h"
#include "o2n/util.h"

typedef char Name[O2N_PATH_MAX + 8];

static bool new_name(Name name, const char *path)
{
    return o2n_snprintf(name, sizeof(Name), "%s.new", path) < (int)sizeof(Name);
}

static bool is_there(const char *path)
{
    return access(path, F_OK) == 0;
}

/* After a cut the new file can be the only one left. */
static bool swap_finished(const char *path, const char *fresh)
{
    return is_there(path) || !is_there(fresh) || rename(fresh, path) == 0;
}

FILE *o2n_file_open(const char *path)
{
    Name fresh;
    if (new_name(fresh, path) && !swap_finished(path, fresh))
        return fopen(fresh, "r");
    return fopen(path, "r");
}

bool o2n_file_replace(const char *path, const void *data, size_t len)
{
    Name fresh;
    if (!new_name(fresh, path) || !swap_finished(path, fresh))
        return false;
    FILE *f = fopen(fresh, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, len, f) == len;
    ok = fflush(f) == 0 && ok;
    ok = fsync(fileno(f)) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(fresh);
        return false;
    }
    if (rename(fresh, path) == 0)
        return true;
    /* The SD card does not rename over a file. From here on the new one stays, whatever happens. */
    remove(path);
    return rename(fresh, path) == 0;
}

static bool gone(const char *path)
{
    return remove(path) == 0 || errno == ENOENT;
}

bool o2n_file_remove(const char *path)
{
    Name fresh;
    return new_name(fresh, path) && gone(fresh) && gone(path);
}
