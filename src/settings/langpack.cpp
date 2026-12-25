// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "langpack.hpp"

#include <sys/stat.h>

extern "C" {
#include "o2n/log.h"
#include "o2n/romfs_io.h"
#include "romfs_list.h"
}

namespace
{

bool isFolder(const std::string& path)
{
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// What the log said last, without its level and "langpack: ".
std::string lastWords()
{
    char line[O2N_LOG_LINE_MAX] = {};
    o2n_log_recent(line, sizeof(line), 1);
    const std::string all = line;
    const size_t start    = all.find(": ");
    return start == std::string::npos ? all : all.substr(start + 2);
}

} // namespace

std::string o2n::ui::langpackLine(const O2nGameInfo* info, const std::string& dir,
                                  const std::string& romfs)
{
    if (!isFolder(dir))
        return "Language pack: none";
    if (romfs.empty())
        return "Language pack: not used, the game's data is missing";
    const std::string inside = dir + "/romfs";

    const char* hidden[O2N_ROMFS_HIDE_MAX];
    O2nRomfsList list{};
    list.hide = hidden;
    for (; info && list.nhide < info->romfs_hide_count; ++list.nhide)
        hidden[list.nhide] = info->romfs_hide[list.nhide];

    struct stat st{};
    const std::string index = romfs + O2N_ROMFS_PACK_SUFFIX "/" O2N_ROMFS_PACK_INDEX;
    const bool listed = stat(index.c_str(), &st) == 0 ? romfs_list_pack(&list, index.c_str())
                                                      : romfs_list_folder(&list, romfs.c_str());
    const uint32_t used =
        listed ? romfs_list_langpack(&list, (isFolder(inside) ? inside : dir).c_str()) : 0;
    romfs_list_free(&list);

    if (!used)
        return "Language pack: not used. " + lastWords();
    return "Language pack: " + std::to_string(used) + (used == 1 ? " file replaces" : " files replace") +
           " the game's at the next start (community pack, not tested by PKP2NX)";
}
