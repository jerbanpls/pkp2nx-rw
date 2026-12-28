// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The app takes the fan program of PKP1.4.1 off the SD card (src/settings/fan.cpp), and nothing else.
//   c++ -std=c++17 -Isrc/settings tests/test_old_fan.cpp src/settings/fan.cpp -o t && ./t EMPTY_FOLDER
#include "fan.hpp"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
namespace fs=std::filesystem; static std::string root; static int stops;
extern "C" const char* o2n_ui_programs(void){return root.c_str();}
extern "C" void o2n_ui_fan_stop(void){++stops;}
using o2n::ui::OldFanProgram; using o2n::ui::removeOldFanProgram;
static void w(fs::path p){fs::create_directories(p.parent_path()); std::ofstream(p)<<"x";}
int main(int,char**v){ root=v[1]; fs::path r=root, us=r/"00FF0000504B4650", other=r/"00FF0000636C6BFF";
 w(other/"exefs.nsp"); w(other/"flags/boot2.flag");
 assert(removeOldFanProgram()==OldFanProgram::NotThere && stops==0);
 for(auto f:{"exefs.nsp","fan.ini","flags/boot2.flag"}) w(us/f);
 assert(removeOldFanProgram()==OldFanProgram::Removed && stops==1 && !fs::exists(us));
 assert(removeOldFanProgram()==OldFanProgram::NotThere && stops==1);
 for(auto f:{"exefs.nsp","fan.ini","flags/boot2.flag","mine.txt"}) w(us/f); // a file that is not ours stays
 assert(removeOldFanProgram()==OldFanProgram::Removed && fs::exists(us/"mine.txt") && !fs::exists(us/"flags") && !fs::exists(us/"exefs.nsp"));
 assert(removeOldFanProgram()==OldFanProgram::NotThere && stops==2); // and is no reason to tell it again
 fs::remove_all(us); w(us/"flags/boot2.flag"); w(us/"exefs.nsp/x"); // the program cannot be deleted: it must not start any more
 assert(removeOldFanProgram()==OldFanProgram::StillThere && !fs::exists(us/"flags/boot2.flag"));
 assert(fs::exists(other/"exefs.nsp") && fs::exists(other/"flags/boot2.flag")); puts("OLD_FAN_PASS"); }
