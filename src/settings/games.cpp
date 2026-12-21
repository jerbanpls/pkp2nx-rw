// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "games.hpp"
extern "C" {
#include "o2n/dump.h"
}
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

namespace o2n::ui
{
namespace
{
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

std::string root()
{
    return o2n_ui_root();
}

std::string logDir()
{
    return root()+"/logs";
}

std::string Game::displayName() const
{
    return hasInfo && info && info->name[0] ? info->name : folder;
}

std::string Game::dir() const
{
    return root()+"/games/"+folder;
}

std::string Game::settingsPath() const
{
    return dir()+"/"+O2N_SETTINGS_NAME;
}

std::string Game::logDir() const
{
    return dir()+"/"+O2N_GAME_LOG_DIR;
}

std::string readText(const std::string& path,size_t limit)
{
    FILE *file=std::fopen(path.c_str(),"rb");
    if(!file)return {};
    std::string text(limit,'\0');
    text.resize(std::fread(text.data(),1,text.size(),file));
    std::fclose(file);
    while(!text.empty()){
        char c=text.back();
        if(c!=' ' && c!='\n' && c!='\r')break;
        text.pop_back();
    }
    return text;
}

bool lastRun(std::string& summary,std::string& dir,std::string& game)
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
    summary=readText(dir+"/last-summary.txt",600);
    return true;
}

uint64_t folderBytes(const std::string& dir,int depth)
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

std::string sizeText(uint64_t bytes)
{
    constexpr uint64_t kb=1024,mb=kb*1024,gb=mb*1024;
    char buffer[64];
    if(bytes>=gb)std::snprintf(buffer,sizeof buffer,"%.1f GB",static_cast<double>(bytes)/gb);
    else if(bytes>=mb)std::snprintf(buffer,sizeof buffer,"%.1f MB",static_cast<double>(bytes)/mb);
    else std::snprintf(buffer,sizeof buffer,"%llu KB",(unsigned long long)((bytes+kb/2)/kb));
    return buffer;
}

int deleteLogs()
{
    int failures=clearFiles(logDir());
    for(const Game& item:listed)failures+=clearFiles(item.logDir());
    return failures;
}

void loadGames()
{
    std::string folder=root()+"/games";
    ensureDirectory(root());
    ensureDirectory(folder);
    char names[32][O2N_NAME_MAX];
    int count=o2n_dump_list(folder.c_str(),names,32);
    std::vector<Game> next;
    for(int i=0;i<count;i++){
        Game item;
        item.folder=names[i];
        item.info=std::make_unique<O2nGameInfo>();
        std::string profile=item.dir()+"/"+O2N_GAME_INFO_NAME;
        item.hasInfo=o2n_game_info_load(item.info.get(),profile.c_str());
        next.push_back(std::move(item));
    }
    listed.swap(next);
}

std::vector<Game>& games()
{
    return listed;
}

const O2nUiApp& runningApp()
{
    return active;
}

void refreshApp()
{
    o2n_ui_running_app(&active);
}

int runningGame()
{
    if(active.rc || !active.pid)return -1;
    for(size_t i=listed.size();i>0;i--){
        auto const& item=listed[i-1];
        if(item.hasInfo && item.info && item.info->title_id==active.tid)return static_cast<int>(i-1);
    }
    return -1;
}

std::string hex16(uint64_t v)
{
    char buffer[17];
    std::snprintf(buffer,sizeof buffer,"%016llX",(unsigned long long)v);
    return buffer;
}
}
