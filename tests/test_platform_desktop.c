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
    app=o2n_ui_running_app();
    CHECK(app.rc==0x10f && !app.pid && !app.tid && !app.self);
    setenv("O2N_UI_APP_TID","123",1);
    app=o2n_ui_running_app();
    CHECK(!app.rc && app.pid==81 && app.tid==0x123 && !app.self);
    CHECK(!o2n_ui_end_app(&app));
    app=o2n_ui_running_app();
    CHECK(app.rc==0x10f && !app.pid);
    icon=o2n_ui_icon_compare(1);
    CHECK(!icon.rc);
    CHECK(icon.same && icon.menu.bytes==19498 && icon.installed.bytes==19498 && !icon.menu.rc && !icon.installed.rc);
    setenv("O2N_UI_ICON","different",1);
    icon=o2n_ui_icon_compare(1);
    CHECK(!icon.rc && !icon.same && icon.menu.bytes==19498 && icon.installed.bytes==20864);
    CHECK(!o2n_ui_icon_cache_clear());
    icon=o2n_ui_icon_compare(1);
    CHECK(!icon.rc && !icon.same);
    if(fails)return 1;
    puts("PLATFORM_DESKTOP_PASS");
}
