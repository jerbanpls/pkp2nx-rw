// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "titles.h"
#include <switch.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(O2nTitleKey) == sizeof(NcmContentMetaKey), "a key as ncm has it");
_Static_assert(offsetof(O2nTitleKey, type) == offsetof(NcmContentMetaKey, type), "");
_Static_assert(sizeof(O2nContentId) == sizeof(NcmContentId), "");
_Static_assert(sizeof(O2nContentId) == sizeof(NcmPlaceHolderId), "");
_Static_assert(sizeof(O2nTitleRecord) == 0x18, "a record's entry as ns has it");
_Static_assert((int)O2N_PLACE_SD == NcmStorageId_SdCard, "");
_Static_assert((int)O2N_PLACE_INTERNAL == NcmStorageId_BuiltInUser, "");

struct O2nStore {
    NcmContentStorage contents;
    NcmContentMetaDatabase list;
};

/* The same bytes under ncm's names. */
static const NcmContentId *content_id(const O2nContentId *id)
{
    return (const NcmContentId *)id;
}

static const NcmPlaceHolderId *part_id(const O2nContentId *id)
{
    return (const NcmPlaceHolderId *)id;
}

static const NcmContentMetaKey *meta_key(const O2nTitleKey *key)
{
    return (const NcmContentMetaKey *)key;
}

uint32_t o2n_store_open(O2nStore **out, O2nPlace place)
{
    *out = NULL;
    O2nStore *store = calloc(1, sizeof *store);
    if (!store)
        return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    Result rc = ncmInitialize();
    if (R_FAILED(rc)) {
        free(store);
        return rc;
    }
    rc = ncmOpenContentStorage(&store->contents, (NcmStorageId)place);
    if (R_SUCCEEDED(rc)) {
        rc = ncmOpenContentMetaDatabase(&store->list, (NcmStorageId)place);
        if (R_SUCCEEDED(rc)) {
            *out = store;
            return rc;
        }
        ncmContentStorageClose(&store->contents);
    }
    ncmExit();
    free(store);
    return rc;
}

void o2n_store_close(O2nStore *store)
{
    if (!store)
        return;
    ncmContentMetaDatabaseClose(&store->list);
    ncmContentStorageClose(&store->contents);
    ncmExit();
    free(store);
}

uint32_t o2n_store_free_bytes(O2nStore *store, uint64_t *bytes)
{
    s64 room = 0;
    const Result rc = ncmContentStorageGetFreeSpaceSize(&store->contents, &room);
    *bytes = R_SUCCEEDED(rc) && room > 0 ? (uint64_t)room : 0;
    return rc;
}

/* ---- contents ---- */

uint32_t o2n_store_part_make(O2nStore *store, const O2nContentId *part, const O2nContentId *content,
                             uint64_t size)
{
    return ncmContentStorageCreatePlaceHolder(&store->contents, content_id(content), part_id(part),
                                              (s64)size);
}

uint32_t o2n_store_part_write(O2nStore *store, const O2nContentId *part, uint64_t at,
                              const void *data, size_t size)
{
    return ncmContentStorageWritePlaceHolder(&store->contents, part_id(part), at, data, size);
}

uint32_t o2n_store_part_drop(O2nStore *store, const O2nContentId *part)
{
    bool there = false;
    const Result rc = ncmContentStorageHasPlaceHolder(&store->contents, &there, part_id(part));
    if (R_FAILED(rc) || !there)
        return rc;
    return ncmContentStorageDeletePlaceHolder(&store->contents, part_id(part));
}

uint32_t o2n_store_part_keep(O2nStore *store, const O2nContentId *part, const O2nContentId *content)
{
    if (hosversionAtLeast(3, 0, 0)) { /* before, each write went out at once */
        const Result rc = ncmContentStorageFlushPlaceHolder(&store->contents);
        if (R_FAILED(rc))
            return rc;
    }
    return ncmContentStorageRegister(&store->contents, content_id(content), part_id(part));
}

uint32_t o2n_store_has(O2nStore *store, const O2nContentId *content, bool *has)
{
    *has = false;
    return ncmContentStorageHas(&store->contents, has, content_id(content));
}

uint32_t o2n_store_size(O2nStore *store, const O2nContentId *content, uint64_t *size)
{
    s64 bytes = 0;
    const Result rc =
        ncmContentStorageGetSizeFromContentId(&store->contents, &bytes, content_id(content));
    *size = (uint64_t)bytes;
    return rc;
}

uint32_t o2n_store_read(O2nStore *store, const O2nContentId *content, uint64_t at, void *data,
                        size_t size)
{
    return ncmContentStorageReadContentIdFile(&store->contents, data, size, content_id(content),
                                              (s64)at);
}

uint32_t o2n_store_drop(O2nStore *store, const O2nContentId *content)
{
    return ncmContentStorageDelete(&store->contents, content_id(content));
}

/* fs is open. Reads the first file whose name ends in .cnmt. */
static Result read_first_cnmt(FsFileSystem *fs, void *data, size_t room, size_t *size)
{
    static const char ending[] = ".cnmt";
    FsDirectoryEntry entry;
    FsDir folder;
    Result rc = fsFsOpenDirectory(fs, "/", FsDirOpenMode_ReadFiles, &folder);
    if (R_FAILED(rc))
        return rc;
    bool found = false;
    s64 got = 1;
    while (R_SUCCEEDED(rc) && !found && got == 1) {
        rc = fsDirRead(&folder, &got, 1, &entry);
        if (R_SUCCEEDED(rc) && got == 1) {
            const size_t length = strnlen(entry.name, sizeof entry.name);
            found = length >= sizeof ending &&
                    !strcmp(entry.name + length - (sizeof ending - 1), ending);
        }
    }
    fsDirClose(&folder);
    if (R_FAILED(rc))
        return rc;
    if (!found)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);

    char path[FS_MAX_PATH] = "/";
    strncat(path, entry.name, sizeof path - 2);
    FsFile file;
    rc = fsFsOpenFile(fs, path, FsOpenMode_Read, &file);
    if (R_FAILED(rc))
        return rc;
    s64 whole = 0;
    u64 read = 0;
    rc = fsFileGetSize(&file, &whole);
    if (R_SUCCEEDED(rc) && (whole < 0 || (u64)whole > room))
        rc = MAKERESULT(Module_Libnx, LibnxError_BadInput);
    if (R_SUCCEEDED(rc))
        rc = fsFileRead(&file, 0, data, (u64)whole, FsReadOption_None, &read);
    fsFileClose(&file);
    *size = read;
    return rc;
}

uint32_t o2n_store_read_cnmt(O2nStore *store, const O2nContentId *content, uint64_t title,
                             void *data, size_t room, size_t *size)
{
    *size = 0;
    char path[FS_MAX_PATH] = {0};
    Result rc = ncmContentStorageGetPath(&store->contents, path, sizeof path, content_id(content));
    if (R_FAILED(rc))
        return rc;
    FsFileSystem fs;
    rc = fsOpenFileSystemWithId(&fs, title, FsFileSystemType_ContentMeta, path,
                                FsContentAttributes_All);
    if (R_FAILED(rc))
        return rc;
    rc = read_first_cnmt(&fs, data, room, size);
    fsFsClose(&fs);
    return rc;
}

/* ---- the list ---- */

uint32_t o2n_store_titles(O2nStore *store, uint64_t title, O2nTitleKey *keys, uint32_t room,
                          uint32_t *count)
{
    s32 total = 0, written = 0;
    const Result rc = ncmContentMetaDatabaseList(
        &store->list, &total, &written, (NcmContentMetaKey *)keys, (s32)room,
        NcmContentMetaType_Application, title, title, title, NcmContentInstallType_Full);
    *count = R_SUCCEEDED(rc) && written > 0 ? (uint32_t)written : 0;
    return rc;
}

uint32_t o2n_store_get(O2nStore *store, const O2nTitleKey *key, void *data, size_t room,
                       size_t *size)
{
    u64 got = 0;
    const Result rc = ncmContentMetaDatabaseGet(&store->list, meta_key(key), &got, data, room);
    *size = R_SUCCEEDED(rc) ? got : 0;
    return rc;
}

uint32_t o2n_store_set(O2nStore *store, const O2nTitleKey *key, const void *data, size_t size)
{
    return ncmContentMetaDatabaseSet(&store->list, meta_key(key), data, size);
}

uint32_t o2n_store_remove(O2nStore *store, const O2nTitleKey *key)
{
    return ncmContentMetaDatabaseRemove(&store->list, meta_key(key));
}

uint32_t o2n_store_commit(O2nStore *store)
{
    return ncmContentMetaDatabaseCommit(&store->list);
}

uint32_t o2n_store_unused(O2nStore *store, const O2nContentId *content, bool *unused)
{
    *unused = false;
    return ncmContentMetaDatabaseLookupOrphanContent(&store->list, unused, content_id(content), 1);
}

/* ---- records ---- */

/*
 * libnx has no calls for writing them. The commands are ns's application manager's, 16
 * PushApplicationRecord, 17 ListApplicationRecordContentMeta, 27 DeleteApplicationRecord and 404
 * InvalidateApplicationControlCache [2.0.0+] (names and numbers: Switchbrew, "NS services", the
 * same since 1.0.0). The manager itself is reached in another way since 3.0.0, which libnx sees to.
 * Switchbrew does not give the layouts of 16 and 17: what is sent is the event in the first byte
 * and the title's ID at 8, or the first entry wanted and the ID, with the entries (O2nTitleRecord)
 * in a mapped buffer.
 */
enum { PUSH = 16, LIST = 17, DELETE = 27, REFRESH = 404 };
/* The last event of a record that installers of home-made titles leave. */
#define EVENT_INSTALLED 3

/* ns is open afterwards when this worked. */
static Result open_manager(Service *manager)
{
    Result rc = nsInitialize();
    if (R_FAILED(rc))
        return rc;
    rc = nsGetApplicationManagerInterface(manager);
    if (R_FAILED(rc))
        nsExit();
    return rc;
}

static void close_manager(Service *manager)
{
    serviceClose(manager);
    nsExit();
}

uint32_t o2n_record_list(uint64_t title, O2nTitleRecord *entries, uint32_t room, uint32_t *count)
{
    *count = 0;
    Service manager;
    Result rc = open_manager(&manager);
    if (R_FAILED(rc))
        return rc;
    const struct {
        u64 first, title;
    } in = { 0, title };
    s32 got = 0;
    rc = serviceDispatchInOut(&manager, LIST, in, got,
        .buffer_attrs = { SfBufferAttr_HipcMapAlias | SfBufferAttr_Out },
        .buffers = { { entries, room * sizeof *entries } });
    if (R_SUCCEEDED(rc) && got > 0)
        *count = (uint32_t)got < room ? (uint32_t)got : room;
    close_manager(&manager);
    return rc;
}

uint32_t o2n_record_push(uint64_t title, const O2nTitleRecord *entries, uint32_t count)
{
    Service manager;
    Result rc = open_manager(&manager);
    if (R_FAILED(rc))
        return rc;
    const struct {
        u8 event, zero[7];
        u64 title;
    } in = { .event = EVENT_INSTALLED, .title = title };
    rc = serviceDispatchIn(&manager, PUSH, in,
        .buffer_attrs = { SfBufferAttr_HipcMapAlias | SfBufferAttr_In },
        .buffers = { { entries, count * sizeof *entries } });
    close_manager(&manager);
    return rc;
}

static Result with_title(u32 command, u64 title)
{
    Service manager;
    Result rc = open_manager(&manager);
    if (R_FAILED(rc))
        return rc;
    rc = serviceDispatchIn(&manager, command, title);
    close_manager(&manager);
    return rc;
}

uint32_t o2n_record_delete(uint64_t title)
{
    return with_title(DELETE, title);
}

uint32_t o2n_record_refresh(uint64_t title)
{
    return hosversionAtLeast(2, 0, 0) ? with_title(REFRESH, title) : 0;
}
