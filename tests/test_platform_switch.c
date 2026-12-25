// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* Runs on the PC against synthetic service responses, never a device. */
#include "../src/settings/platform.h"
#include <switch.h>
#include <stdio.h>
#include <string.h>
static int fails;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++fails;}}while(0)
static unsigned err_stage, mode, closed, exited, called[16];
static uint64_t count[2], process=42, title=123, self=41;
static Result step(unsigned id){++called[id];return err_stage==id?0x999:0;}
Result pmdmntInitialize(void){return step(1);}
void pmdmntExit(void){++exited;}
Result pmdmntGetApplicationProcessId(u64*x){*x=process;return step(2);}
Result pmdmntGetProgramId(u64*x,u64 pid){CHECK(pid==process);*x=title;return step(3);}
Result svcGetProcessId(u64*x,Handle h){CHECK(h==CUR_PROCESS_HANDLE);*x=self;return step(4);}
Result pmshellInitialize(void){return step(5);}
void pmshellExit(void){++exited;}
Result pmshellTerminateProcess(u64 p){CHECK(p==42);return step(6);}
Result nsInitialize(void){return step(7);}
void nsExit(void){++exited;}
Result nsGetApplicationManagerInterface(Service*s){(void)s;return step(10);}
void serviceClose(Service*s){(void)s;++closed;}
Result mock_dispatch(Service*s,unsigned id){(void)s;CHECK(id==401);return step(11);}
Result nsGetApplicationControlData(NsApplicationControlSource source,u64 tid,NsApplicationControlData *d,size_t cap,u64*n)
{
    CHECK(source==0 || source==2);
    CHECK(tid==123 && cap>=sizeof *d);
    memset(d,0x11,sizeof *d);
    d->icon[0]=source==2&&mode?9:8;
    unsigned index=source==0?0:1;
    *n=count[index];
    return step(index+8);
}
const char *o2n_sd_root(void){return "synthetic";}
int main(void)
{
    O2nUiApp a;
    O2nUiIcon i;
    CHECK(!strcmp(o2n_ui_root(),"synthetic"));
    for(err_stage=0;err_stage<=11;++err_stage){
        exited=closed=0;
        a=o2n_ui_running_app();
        bool app_err=err_stage>=1&&err_stage<=3;
        CHECK(a.rc==(app_err?0x999:0) && a.pid==(app_err?0:process) && a.tid==(app_err?0:title) && !a.self);
        CHECK(exited==(err_stage!=1));
        exited=0;
        const O2nUiApp game={.pid=42};
        CHECK(o2n_ui_end_app(&game)==((err_stage==5||err_stage==6)?0x999:0));
        CHECK(exited==(err_stage!=5));
        exited=0;
        count[0]=count[1]=0x4004;
        i=o2n_ui_icon_compare(123);
        CHECK(i.rc==(err_stage==7?0x999:0));
        CHECK(i.menu.rc==(err_stage==8?0x999:0) && i.installed.rc==(err_stage==9?0x999:0));
        CHECK(i.menu.bytes==((err_stage==7||err_stage==8)?0:4));
        CHECK(i.installed.bytes==((err_stage==7||err_stage==9)?0:4));
        CHECK(i.same==!(err_stage>=7&&err_stage<=9));
        CHECK(exited==(err_stage!=7));
        exited=0;
        CHECK(o2n_ui_icon_cache_clear()==((err_stage==7||err_stage==10||err_stage==11)?0x999:0));
        CHECK(closed==(err_stage!=7&&err_stage!=10) && exited==(err_stage!=7));
    }
    err_stage=0;
    count[0]=count[1]=0x4004;
    mode=1;
    i=o2n_ui_icon_compare(123);
    CHECK(!i.rc && !i.same);
    mode=0;
    for(unsigned n=0;n<3;++n){count[0]=0x4000+n;count[1]=0x4002;
        i=o2n_ui_icon_compare(123);
        CHECK(!i.rc && i.menu.bytes==n && i.same==(n==2));}
    self=process;
    a=o2n_ui_running_app();CHECK(a.self);
    if(fails)return 1;
    puts("PLATFORM_SWITCH_PASS");
}
