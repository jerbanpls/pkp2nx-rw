// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "games.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <string>
#include <utime.h>
#include <unistd.h>
namespace fs=std::filesystem;
using namespace o2n::ui;
static unsigned fails;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"%d: %s\n",__LINE__,#x);++fails;}}while(0)
static void write(const std::string& path,const std::string& bytes)
{
    std::ofstream f(path,std::ios::binary);
    f.write(bytes.data(),bytes.size());
    CHECK(f.good());
}
static void timestamp(const std::string& path,time_t stamp)
{
    struct utimbuf times{stamp,stamp};
    CHECK(utime(path.c_str(),&times)==0);
}
int main(int argc,char**argv)
{
    if(argc!=2)return 2;
    std::string scratch=std::string(argv[1])+"/games-XXXXXX";
    if(!mkdtemp(scratch.data()))return 2;
    setenv("O2N_SD_ROOT",scratch.c_str(),1);
    unsetenv("O2N_UI_APP_TID");
    for(auto path:{"/games/z/logs/sub","/games/a/logs","/games/.hidden","/logs"})fs::create_directories(scratch+path);
    write(scratch+"/games/z/game.ini","title_id=0x100\nname=Example\n");
    write(scratch+"/games/a/game.ini","name=Invalid title\n");
    write(scratch+"/games/regular","x");
    CHECK(onCard("games")==scratch+"/games" && logDir()==scratch+"/logs");
    loadGames();CHECK(games().size()==2);
    if(games().size()!=2)return 1;
    CHECK(games()[0].folder=="a" && !games()[0].info);
    CHECK(games()[0].displayName()=="a");
    const Game z=games()[1]; // a copy outlives the list
    CHECK(z.folder=="z"&&z.info&&z.info->title_id==0x100&&z.displayName()=="Example");
    CHECK(z.dir==scratch+"/games/z"&&z.settingsPath()==z.dir+"/settings.ini"&&z.logDir()==z.dir+"/logs");
    std::string summary="old",dir="old",game="old";
    CHECK(!lastRun(summary,dir,game)&&summary=="old"&&dir=="old"&&game=="old");
    write(z.logDir()+"/last-summary.txt","hello\r\n ");
    write(z.logDir()+"/sub/record","abc");
    write(scratch+"/logs/last-summary.txt","shared");
    timestamp(z.logDir()+"/last-summary.txt",100);
    timestamp(scratch+"/logs/last-summary.txt",99);
    CHECK(lastRun(summary,dir,game)&&summary=="hello"&&dir==z.logDir()&&game=="Example");
    timestamp(scratch+"/logs/last-summary.txt",101);
    CHECK(lastRun(summary,dir,game)&&summary=="shared"&&game.empty());
    write(scratch+"/logs/last-summary.txt",std::string(700,'x'));
    CHECK(lastRun(summary,dir,game)&&summary.size()==600);
    CHECK(readText(z.logDir()+"/last-summary.txt",3)=="hel");
    CHECK(readText(scratch+"/missing").empty());
    CHECK(folderBytes(z.logDir(),0)==8&&folderBytes(z.logDir(),1)==11);
    fs::create_symlink(z.logDir()+"/sub/record",z.logDir()+"/link");
    CHECK(folderBytes(z.logDir())==11);
    CHECK(folderBytes(z.logDir()+"/sub/record")==0);
    CHECK(sizeText(0)=="0 KB" && sizeText(1536)=="2 KB" && sizeText(512)=="0 KB" && sizeText(2560)=="2 KB");
    CHECK(sizeText(1048576)=="1.0 MB" && sizeText(1073741824)=="1.0 GB");
    CHECK(hex16(0xabc)=="0000000000000ABC");
    refreshApp();CHECK(runningApp().pid==0&&!runningGame());
    setenv("O2N_UI_APP_TID","100",1);refreshApp();
    CHECK(runningApp().tid==0x100&&runningGame()==&games()[1]);
    CHECK(deleteLogs()==0);
    CHECK(!fs::exists(z.logDir()+"/last-summary.txt")&&!fs::is_symlink(z.logDir()+"/link"));
    CHECK(fs::exists(z.logDir()+"/sub/record")&&fs::exists(z.dir+"/game.ini"));
    CHECK(!fs::exists(scratch+"/logs/last-summary.txt"));
    loadGames();CHECK(games().size()==2&&z.info->title_id==0x100);
    if(fails)return 1;
    std::puts("GAMES_PASS");
}
