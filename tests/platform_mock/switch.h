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
Result nsInitialize(void);void nsExit(void);
Result nsGetApplicationControlData(NsApplicationControlSource,u64,NsApplicationControlData*,size_t,u64*);
Result nsGetApplicationManagerInterface(Service*);
void serviceClose(Service*);
Result mock_dispatch(Service*,unsigned);
#define serviceDispatch(s,c,...) mock_dispatch(s,c)
