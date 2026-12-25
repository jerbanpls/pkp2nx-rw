// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* Synthetic definitions for the platform seam test. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;
typedef int64_t s64;
typedef uint32_t Result;
typedef uint32_t Handle;
typedef struct { Handle session; unsigned own_handle; } Service;
typedef struct { char bytes[0x4000]; } NacpStruct;
typedef struct { NacpStruct nacp; unsigned char icon[0x20000]; } NsApplicationControlData;
typedef enum {NsApplicationControlSource_CacheOnly,NsApplicationControlSource_Storage,NsApplicationControlSource_StorageOnly} NsApplicationControlSource;
#define R_SUCCEEDED(rc) ((rc)==0)
#define R_FAILED(rc) ((rc)!=0)
#define CUR_PROCESS_HANDLE 0xffff8001u
#define INVALID_HANDLE 0u
#define MAKERESULT(m,d) ((m)|((d)<<9))
#define Module_Libnx 345
#define LibnxError_OutOfMemory 6
Result pmdmntInitialize(void);void pmdmntExit(void);
Result pmdmntGetApplicationProcessId(u64*);Result pmdmntGetProgramId(u64*,u64);
Result pmshellInitialize(void);void pmshellExit(void);Result pmshellTerminateProcess(u64);
Result svcGetProcessId(u64*,Handle);
void svcSleepThread(s64);
Result nsInitialize(void);void nsExit(void);
Result nsGetApplicationControlData(NsApplicationControlSource,u64,NsApplicationControlData*,size_t,u64*);
Result nsGetApplicationManagerInterface(Service*);
void serviceClose(Service*);
Result mock_dispatch(Service*,unsigned);
#define serviceDispatch(s,c,...) mock_dispatch(s,c)
/* The saves. */
typedef int32_t s32;
typedef struct { u64 uid[2]; } AccountUid;
typedef struct { Service s; } AccountProfile;
typedef struct { AccountUid uid; u64 edited; char nickname[0x20]; } AccountProfileBase;
typedef struct { int unused; } AccountUserData;
typedef struct { Service s; } FsFileSystem;
typedef struct { Service s; } FsSaveDataInfoReader;
typedef enum {FsSaveDataSpaceId_System,FsSaveDataSpaceId_User} FsSaveDataSpaceId;
enum {FsSaveDataType_System,FsSaveDataType_Account,FsSaveDataType_Bcat,FsSaveDataType_Device};
enum {FsSaveDataRank_Primary,FsSaveDataRank_Secondary};
enum {AccountServiceType_Application,AccountServiceType_System};
typedef struct { u64 save_data_id; u8 save_data_space_id,save_data_type; AccountUid uid;
                 u64 application_id; u8 save_data_rank; } FsSaveDataInfo;
typedef struct { s64 data_size,journal_size; } FsSaveDataExtraData;
#define LibnxError_NotFound 2
Result fsOpenSaveDataInfoReader(FsSaveDataInfoReader*,FsSaveDataSpaceId);
Result fsSaveDataInfoReaderRead(FsSaveDataInfoReader*,FsSaveDataInfo*,size_t,s64*);
void fsSaveDataInfoReaderClose(FsSaveDataInfoReader*);
Result fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(void*,size_t,FsSaveDataSpaceId,u64);
Result fsExtendSaveDataFileSystem(FsSaveDataSpaceId,u64,s64,s64);
Result fsFsGetFreeSpace(FsFileSystem*,const char*,s64*);
Result fsdevMountSaveData(const char*,u64,AccountUid);
Result fsdevMountSaveDataReadOnly(const char*,u64,AccountUid);
Result fsdevCommitDevice(const char*);int fsdevUnmountDevice(const char*);
FsFileSystem *fsdevGetDeviceFileSystem(const char*);
Result accountInitialize(int);void accountExit(void);
Result accountGetProfile(AccountProfile*,AccountUid);void accountProfileClose(AccountProfile*);
Result accountProfileGet(AccountProfile*,AccountUserData*,AccountProfileBase*);
