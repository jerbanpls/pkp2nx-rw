// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <switch.h>
#include <string.h>

/*
 * A save is a file system of its own in the console's memory, and it has a
 * journal (Switchbrew, "Savedata"): what is written goes to free blocks beside
 * the old ones, and only a commit makes the new blocks the valid ones, all at
 * once. Without a commit the console finds the save as it was at the last one,
 * also after a power cut. The size of the journal limits how much can be
 * written between two commits.
 */

#define DEVICE "pkpsave"
#define UNIT (1u << 20) /* saves grow in whole MiB */

/* The entry of this title in the console's list of saves; with a player: that account's. Only
   account saves in the console's own memory count. */
static bool next_save(FsSaveDataInfoReader *list, uint64_t tid, const O2nUiPlayer *player,
                      FsSaveDataInfo *info, Result *rc)
{
    s64 got = 0;
    while (R_SUCCEEDED(*rc = fsSaveDataInfoReaderRead(list, info, 1, &got)) && got == 1) {
        if (info->application_id == tid && info->save_data_type == FsSaveDataType_Account &&
            info->save_data_rank == FsSaveDataRank_Primary &&
            (!player || !memcmp(&info->uid, player->id, sizeof info->uid)))
            return true;
    }
    return false;
}

static Result find_save(uint64_t tid, const O2nUiPlayer *player, FsSaveDataInfo *info)
{
    FsSaveDataInfoReader list;
    Result rc = fsOpenSaveDataInfoReader(&list, FsSaveDataSpaceId_User);
    if (R_FAILED(rc))
        return rc;
    const bool found = next_save(&list, tid, player, info, &rc);
    fsSaveDataInfoReaderClose(&list);
    return found || R_FAILED(rc) ? rc : MAKERESULT(Module_Libnx, LibnxError_NotFound);
}

static void read_name(O2nUiPlayer *player)
{
    AccountUid uid;
    AccountProfile profile;
    AccountProfileBase base;
    memcpy(&uid, player->id, sizeof uid);
    if (R_FAILED(accountGetProfile(&profile, uid)))
        return;
    if (R_SUCCEEDED(accountProfileGet(&profile, NULL, &base)))
        memcpy(player->name, base.nickname, sizeof base.nickname); /* the rest is 0 */
    accountProfileClose(&profile);
}

uint32_t o2n_ui_save_players(uint64_t tid, O2nUiPlayer *players, uint32_t most, uint32_t *count)
{
    *count = 0;
    FsSaveDataInfoReader list;
    Result rc = fsOpenSaveDataInfoReader(&list, FsSaveDataSpaceId_User);
    if (R_FAILED(rc))
        return rc;
    FsSaveDataInfo info;
    while (*count < most && next_save(&list, tid, NULL, &info, &rc)) {
        O2nUiPlayer *const player = &players[(*count)++];
        memset(player, 0, sizeof *player);
        memcpy(player->id, &info.uid, sizeof player->id);
    }
    fsSaveDataInfoReaderClose(&list);
    if (R_FAILED(rc))
        return rc;
    /* Without the names the saves are still there. */
    if (R_SUCCEEDED(accountInitialize(AccountServiceType_System))) {
        for (uint32_t i = 0; i < *count; ++i)
            read_name(&players[i]);
        accountExit();
    }
    return 0;
}

static Result read_sizes(const FsSaveDataInfo *info, FsSaveDataExtraData *sizes)
{
    return fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(
        sizes, sizeof *sizes, (FsSaveDataSpaceId)info->save_data_space_id, info->save_data_id);
}

O2nUiSave o2n_ui_save_open(uint64_t tid, const O2nUiPlayer *player, bool write)
{
    FsSaveDataInfo info;
    O2nUiSave save = { .rc = find_save(tid, player, &info), .path = DEVICE ":" };
    if (save.rc)
        return save;
    save.rc = write ? fsdevMountSaveData(DEVICE, tid, info.uid)
                    : fsdevMountSaveDataReadOnly(DEVICE, tid, info.uid);
    if (save.rc)
        return save;

    s64 room = 0;
    FsSaveDataExtraData sizes;
    FsFileSystem *const files = fsdevGetDeviceFileSystem(DEVICE);
    if (files && R_SUCCEEDED(fsFsGetFreeSpace(files, "/", &room)) && room > 0)
        save.room = room;
    if (R_SUCCEEDED(read_sizes(&info, &sizes)) && sizes.journal_size > 0)
        save.journal = sizes.journal_size;
    return save;
}

uint32_t o2n_ui_save_commit(void)
{
    return fsdevCommitDevice(DEVICE);
}

void o2n_ui_save_close(void)
{
    fsdevUnmountDevice(DEVICE);
}

/* The same request the game's own title makes when its save gets too small. */
uint32_t o2n_ui_save_grow(uint64_t tid, const O2nUiPlayer *player, uint64_t more)
{
    FsSaveDataInfo info;
    FsSaveDataExtraData sizes;
    Result rc = find_save(tid, player, &info);
    if (R_SUCCEEDED(rc))
        rc = read_sizes(&info, &sizes);
    if (R_FAILED(rc))
        return rc;
    const s64 size = (sizes.data_size + (s64)more + UNIT - 1) / UNIT * UNIT;
    return fsExtendSaveDataFileSystem((FsSaveDataSpaceId)info.save_data_space_id,
                                      info.save_data_id, size, sizes.journal_size);
}

uint64_t o2n_ui_card_room(void)
{
    s64 room = 0;
    FsFileSystem *const card = fsdevGetDeviceFileSystem("sdmc");
    return card && R_SUCCEEDED(fsFsGetFreeSpace(card, "/", &room)) && room > 0 ? room : 0;
}

void o2n_ui_card_flush(void)
{
    fsdevCommitDevice("sdmc");
}
