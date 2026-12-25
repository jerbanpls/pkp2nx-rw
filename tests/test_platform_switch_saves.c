// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* The console's saves against a made-up list of them: only the asked title's account saves are
   ever opened or changed. Runs on the PC, never a device. */
#include "../src/settings/platform.h"
#include <switch.h>
#include <stdio.h>
#include <string.h>
static int fails;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++fails;}}while(0)
enum { GAME = 100, OTHER = 200 };
static const FsSaveDataInfo all[] = {
    { 1, 1, FsSaveDataType_Account, {{1,1}}, OTHER, 0 },
    { 2, 1, FsSaveDataType_Device,  {{0,0}}, GAME,  0 },
    { 3, 1, FsSaveDataType_Account, {{1,1}}, GAME,  1 },
    { 4, 1, FsSaveDataType_Account, {{1,1}}, GAME,  0 },
    { 5, 1, FsSaveDataType_Account, {{2,2}}, GAME,  0 },
    { 6, 1, FsSaveDataType_Account, {{3,3}}, OTHER, 0 },
};
static unsigned step, bad, at, open, mounted, grown_id;
static s64 grown;
static bool read_only;
static Result next(void){return ++step==bad?0x999:0;}
Result fsOpenSaveDataInfoReader(FsSaveDataInfoReader*r,FsSaveDataSpaceId s)
{(void)r;CHECK(s==FsSaveDataSpaceId_User);at=0;Result rc=next();open+=!rc;return rc;}
Result fsSaveDataInfoReaderRead(FsSaveDataInfoReader*r,FsSaveDataInfo*o,size_t n,s64*got)
{
    (void)r;CHECK(n==1 && open);
    const Result rc=next();
    if(rc)return rc;
    *got=at<sizeof all/sizeof*all;
    if(*got)*o=all[at++];
    return 0;
}
void fsSaveDataInfoReaderClose(FsSaveDataInfoReader*r){(void)r;--open;}
Result fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(void*o,size_t n,FsSaveDataSpaceId s,u64 id)
{
    CHECK(n==sizeof(FsSaveDataExtraData) && s==FsSaveDataSpaceId_User && (id==4||id==5));
    *(FsSaveDataExtraData*)o=(FsSaveDataExtraData){.data_size=(3<<20)+5,.journal_size=7<<20};
    return next();
}
Result fsExtendSaveDataFileSystem(FsSaveDataSpaceId s,u64 id,s64 size,s64 journal)
{CHECK(s==FsSaveDataSpaceId_User && journal==7<<20);const Result rc=next();if(!rc){grown_id=id;grown=size;}return rc;}
static FsFileSystem fs;
Result fsFsGetFreeSpace(FsFileSystem*f,const char*p,s64*o){CHECK(f==&fs && !strcmp(p,"/"));*o=1234;return next();}
static Result mount(u64 t,AccountUid u,bool ro)
{CHECK(t==GAME && u.uid[0]==2 && !mounted);const Result rc=next();mounted=!rc;read_only=ro;return rc;}
Result fsdevMountSaveData(const char*n,u64 t,AccountUid u){(void)n;return mount(t,u,false);}
Result fsdevMountSaveDataReadOnly(const char*n,u64 t,AccountUid u){(void)n;return mount(t,u,true);}
Result fsdevCommitDevice(const char*n){CHECK(!strcmp(n,"pkpsave")||!strcmp(n,"sdmc"));return next();}
int fsdevUnmountDevice(const char*n){CHECK(!strcmp(n,"pkpsave"));mounted=0;return 0;}
FsFileSystem *fsdevGetDeviceFileSystem(const char*n){(void)n;return &fs;}
static unsigned accounts;
Result accountInitialize(int t){CHECK(t==AccountServiceType_System);const Result rc=next();accounts+=!rc;return rc;}
void accountExit(void){--accounts;}
static AccountUid asked;
Result accountGetProfile(AccountProfile*p,AccountUid u){(void)p;asked=u;return next();}
void accountProfileClose(AccountProfile*p){(void)p;}
Result accountProfileGet(AccountProfile*p,AccountUserData*d,AccountProfileBase*b)
{
    (void)p;CHECK(!d);
    memset(b->nickname,'a'+(int)asked.uid[0],sizeof b->nickname); /* no 0 at its end */
    return next();
}
int main(void)
{
    O2nUiPlayer players[8];
    uint32_t count;
    const O2nUiPlayer bob={.id={2,2}}, none={.id={3,3}};
    for(bad=0;bad<20;++bad){
        step=0;
        const uint32_t rc=o2n_ui_save_players(GAME,players,8,&count);
        CHECK(!open && !accounts);
        CHECK((rc!=0)==(bad>=1&&bad<=8)); /* the names may fail */
        if(!rc){
            CHECK(count==2 && players[0].id[0]==1 && players[1].id[0]==2);
            CHECK(bad || (strlen(players[1].name)==32 && players[1].name[0]=='c'));
        }
        step=0;
        const O2nUiSave save=o2n_ui_save_open(GAME,&bob,bad%2);
        CHECK(!open && (save.rc==0)==(bool)mounted);
        CHECK((save.rc!=0)==(bad>=1&&bad<=7));
        CHECK(bad || (save.room==1234 && save.journal==7<<20 && read_only && !strcmp(save.path,"pkpsave:")));
        o2n_ui_save_close();
        step=0;
        grown=0;
        CHECK((o2n_ui_save_grow(GAME,&bob,10)!=0)==(bad>=1&&bad<=8));
        CHECK(!grown || (grown==4<<20 && grown_id==5));
    }
    bad=0;
    CHECK(o2n_ui_save_players(GAME,players,1,&count)==0 && count==1);
    CHECK(o2n_ui_save_open(GAME,&none,true).rc && !mounted);
    CHECK(o2n_ui_save_open(300,&bob,true).rc && !mounted);
    CHECK(o2n_ui_save_grow(GAME,&none,1) && o2n_ui_save_grow(300,&bob,1));
    CHECK(!o2n_ui_save_commit() && o2n_ui_card_room()==1234);
    if(fails)return 1;
    puts("PLATFORM_SWITCH_SAVES_PASS");
}
