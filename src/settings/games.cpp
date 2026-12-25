// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "games.hpp"
extern "C" {
#include "o2n/dump.h"
}
#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

// Defined by their full names: what does not match the header does not compile.
using namespace o2n::ui;

namespace
{
constexpr int MOST_GAMES=32;
std::vector<Game> listed;
O2nUiApp active{};

void ensureDirectory(const std::string& path)
{
#ifdef _WIN32
    _mkdir(path.c_str());
#else
    mkdir(path.c_str(), 0777);
#endif
}

/* Stat without following links, even when measuring a folder on a PC. */
bool fileStatus(const std::string& path,struct stat& status)
{
#ifdef _WIN32
    return stat(path.c_str(), &status)==0;
#else
    return lstat(path.c_str(), &status)==0;
#endif
}

bool isDot(const char *name)
{
    return name[0]=='.' && (!name[1] || (name[1]=='.' && !name[2]));
}

/* Read only the immediate log directory. It may contain capture files of
   different types, while directories belong to other features. */
int clearFiles(const std::string& path)
{
    DIR *stream=opendir(path.c_str());
    if(!stream)return 0;
    int failures=0;
    while(auto *entry=readdir(stream)){
        if(isDot(entry->d_name))continue;
        std::string item=path+"/"+entry->d_name;
        struct stat info{};
        if(!fileStatus(item,info)){
            ++failures;
        }else if(!S_ISDIR(info.st_mode) && std::remove(item.c_str())!=0){
            ++failures;
        }
    }
    closedir(stream);
    return failures;
}
}

Game::Game(const std::string& name) : folder(name), dir(onCard("games/"+name))
{
    auto read=std::make_shared<O2nGameInfo>();
    if(o2n_profile_load(read.get(),(dir+"/"+O2N_GAME_INFO_NAME).c_str()))info=read;
}

std::string Game::displayName() const
{
    return info && info->name[0] ? info->name : folder;
}

std::string Game::settingsPath() const
{
    return dir+"/"+O2N_SETTINGS_NAME;
}

std::string Game::logDir() const
{
    return dir+"/"+O2N_GAME_LOG_DIR;
}

std::string o2n::ui::onCard(const std::string& below)
{
    return std::string(o2n_ui_root())+"/"+below;
}

std::string o2n::ui::logDir()
{
    return onCard("logs");
}

std::string o2n::ui::readText(const std::string& path,size_t most)
{
    FILE *file=std::fopen(path.c_str(),"rb");
    if(!file)return {};
    std::string text(most,'\0');
    text.resize(std::fread(text.data(),1,text.size(),file));
    std::fclose(file);
    while(!text.empty()){
        char c=text.back();
        if(c!=' ' && c!='\n' && c!='\r')break;
        text.pop_back();
    }
    return text;
}

void o2n::ui::logLine(const std::string& name,const std::string& line)
{
    ensureDirectory(logDir());
    const std::string path=logDir()+"/"+name+".log";
    struct stat info{};
    const bool large=stat(path.c_str(),&info)==0 && info.st_size>256*1024;
    FILE *file=std::fopen(path.c_str(),large?"w":"a");
    if(!file)return;
    char when[32]="";
    const std::time_t now=std::time(nullptr);
    if(const std::tm *t=std::localtime(&now))
        std::strftime(when,sizeof when,"%Y-%m-%d %H:%M:%S",t);
    std::fprintf(file,"%s %s: %s\n",when,name.c_str(),line.c_str());
    std::fclose(file);
}

bool o2n::ui::lastRun(std::string& summary,std::string& dir,std::string& game)
{
    struct Candidate {
        std::string path, name;
        time_t stamp{};
        bool exists=false;
    } mostRecent;
    auto consider=[&](const std::string& folder,const std::string& name){
        struct stat info{};
        std::string path=folder+"/last-summary.txt";
        if(stat(path.c_str(),&info)!=0 || !S_ISREG(info.st_mode))return;
        if(!mostRecent.exists || info.st_mtime>=mostRecent.stamp)
            mostRecent={folder,name,info.st_mtime,true};
    };
    consider(logDir(),"");
    for(const Game& item:listed)consider(item.logDir(),item.displayName());
    if(!mostRecent.exists)return false;
    dir=mostRecent.path;
    game=mostRecent.name;
    // the runtime writes a line or two; more is not one of its files
    summary=readText(dir+"/last-summary.txt",600);
    return true;
}

uint64_t o2n::ui::folderBytes(const std::string& dir,int depth)
{
    DIR *stream=opendir(dir.c_str());
    if(!stream)return 0;
    uint64_t bytes=0;
    while(auto *entry=readdir(stream)){
        if(isDot(entry->d_name))continue;
        std::string path=dir+"/"+entry->d_name;
        struct stat info{};
        if(!fileStatus(path,info))continue;
        if(S_ISREG(info.st_mode))bytes+=info.st_size;
        else if(depth>0 && S_ISDIR(info.st_mode))bytes+=folderBytes(path,depth-1);
    }
    closedir(stream);
    return bytes;
}

std::string o2n::ui::sizeText(uint64_t bytes)
{
    constexpr uint64_t kb=1024,mb=kb*1024,gb=mb*1024;
    char buffer[64];
    if(bytes>=gb)std::snprintf(buffer,sizeof buffer,"%.1f GB",static_cast<double>(bytes)/gb);
    else if(bytes>=mb)std::snprintf(buffer,sizeof buffer,"%.1f MB",static_cast<double>(bytes)/mb);
    else std::snprintf(buffer,sizeof buffer,"%.0f KB",static_cast<double>(bytes)/kb);
    return buffer;
}

// Each folder of logs, not what is in folders below it.
int o2n::ui::deleteLogs()
{
    int left=clearFiles(logDir());
    for(const Game& item:listed)left+=clearFiles(item.logDir());
    return left;
}

void o2n::ui::loadGames()
{
    const std::string folder=onCard("games");
    ensureDirectory(o2n_ui_root());
    ensureDirectory(folder);
    char names[MOST_GAMES][O2N_NAME_MAX];
    const int found=o2n_dump_list(folder.c_str(),names,MOST_GAMES);

    std::vector<Game> next;
    for(int i=0;i<found;++i)next.emplace_back(names[i]);
    listed=std::move(next);
}

const std::vector<Game>& o2n::ui::games()
{
    return listed;
}

void o2n::ui::refreshApp()
{
    active=o2n_ui_running_app();
}

const O2nUiApp& o2n::ui::runningApp()
{
    return active;
}

const Game* o2n::ui::runningGame()
{
    if(active.rc || !active.pid)return nullptr;
    // of two folders with the same title the last one counts
    const auto runs=[](const Game& item){return item.info && item.info->title_id==active.tid;};
    const auto found=std::find_if(listed.rbegin(),listed.rend(),runs);
    return found==listed.rend()?nullptr:&*found;
}

std::string o2n::ui::hex16(uint64_t number)
{
    char digits[17];
    std::snprintf(digits,sizeof digits,"%016" PRIX64,number);
    return digits;
}
