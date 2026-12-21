// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "../src/settings/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++fails;}}while(0)
int main(void)
{
    unsetenv("O2N_SD_ROOT");
    unsetenv("O2N_UI_APP_TID");
    unsetenv("O2N_UI_ICON");
    O2nUiApp app;
    O2nUiIcon icon;
    CHECK(!strcmp(o2n_ui_root(),"./sd"));
    setenv("O2N_SD_ROOT","synthetic/card",1);
    CHECK(!strcmp(o2n_ui_root(),"synthetic/card"));
    setenv("O2N_SD_ROOT","",1);
    CHECK(!strcmp(o2n_ui_root(),"./sd"));
    o2n_ui_running_app(&app);
    CHECK(app.rc==0x10f && !app.pid && !app.tid && !app.self);
    setenv("O2N_UI_APP_TID","123",1);
    o2n_ui_running_app(&app);
    CHECK(!app.rc && app.pid==81 && app.tid==0x123 && !app.self);
    CHECK(!o2n_ui_end_app(1));
    o2n_ui_running_app(&app);
    CHECK(app.rc==0x10f && !app.pid);
    CHECK(!o2n_ui_icon_compare(1,&icon));
    CHECK(icon.same && icon.cache_bytes==19498 && icon.storage_bytes==19498 && !icon.rc_cache && !icon.rc_storage);
    setenv("O2N_UI_ICON","different",1);
    CHECK(!o2n_ui_icon_compare(1,&icon) && !icon.same && icon.cache_bytes==19498 && icon.storage_bytes==20864);
    CHECK(!o2n_ui_icon_cache_clear());
    CHECK(!o2n_ui_icon_compare(1,&icon) && !icon.same);
    if(fails)return 1;
    puts("PLATFORM_DESKTOP_PASS");
}
