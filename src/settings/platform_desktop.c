// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <stdlib.h>
#include <string.h>

/* Only this implementation reads the synthetic desktop environment. */
const char *o2n_ui_root(void)
{
    const char *root = getenv("O2N_SD_ROOT");
    return root && root[0] ? root : "./sd";
}

void o2n_ui_running_app(O2nUiApp *out)
{
    const char *title = getenv("O2N_UI_APP_TID");
    *out = (O2nUiApp){0};
    if (!title || !title[0]) {
        out->rc = 0x10f;
        return;
    }
    out->pid = 81;
    out->tid = strtoull(title, NULL, 16);
}

uint32_t o2n_ui_end_app(uint64_t pid)
{
    (void)pid;
#ifdef _WIN32
    _putenv_s("O2N_UI_APP_TID", "");
#else
    unsetenv("O2N_UI_APP_TID");
#endif
    return 0;
}

uint32_t o2n_ui_icon_compare(uint64_t tid, O2nUiIcon *out)
{
    (void)tid;
    const char *scenario = getenv("O2N_UI_ICON");
    bool mismatch = scenario && strcmp(scenario, "different") == 0;
    *out = (O2nUiIcon){
        .cache_bytes = 19498,
        .storage_bytes = mismatch ? 20864 : 19498,
        .same = !mismatch
    };
    return 0;
}

uint32_t o2n_ui_icon_cache_clear(void)
{
    return 0;
}
