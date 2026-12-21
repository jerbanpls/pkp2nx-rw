// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <o2n/sdroot.h>
#include <switch.h>
#include <stdlib.h>
#include <string.h>

const char *o2n_ui_root(void)
{
    return o2n_sd_root();
}

void o2n_ui_running_app(O2nUiApp *out)
{
    O2nUiApp answer = {0};
    uint64_t process, program;
    answer.rc = pmdmntInitialize();
    if (R_SUCCEEDED(answer.rc)) {
        answer.rc = pmdmntGetApplicationProcessId(&process);
        if (R_SUCCEEDED(answer.rc))
            answer.rc = pmdmntGetProgramId(&program, process);
        if (R_SUCCEEDED(answer.rc)) {
            answer.pid = process;
            answer.tid = program;
            uint64_t current = 0;
            if (R_SUCCEEDED(svcGetProcessId(&current, CUR_PROCESS_HANDLE)))
                answer.self = process == current;
        }
        pmdmntExit();
    }
    *out = answer;
}

uint32_t o2n_ui_end_app(uint64_t pid)
{
    Result result = pmshellInitialize();
    if (R_SUCCEEDED(result)) {
        result = pmshellTerminateProcess(pid);
        pmshellExit();
    }
    return result;
}

/* Public libnx control-data layout puts the icon after the NACP. The returned
 * byte count includes both. Bound the icon size before comparing buffers. */
static Result read_icon(NsApplicationControlSource source, uint64_t title,
                        NsApplicationControlData *buffer, uint64_t *bytes)
{
    uint64_t total = 0;
    Result result = nsGetApplicationControlData(source, title, buffer,
                                               sizeof *buffer, &total);
    *bytes = 0;
    if (R_SUCCEEDED(result) && total > offsetof(NsApplicationControlData, icon)) {
        uint64_t n = total - offsetof(NsApplicationControlData, icon);
        *bytes = n > sizeof buffer->icon ? sizeof buffer->icon : n;
    }
    return result;
}

uint32_t o2n_ui_icon_compare(uint64_t tid, O2nUiIcon *out)
{
    *out = (O2nUiIcon){0};
    Result result = nsInitialize();
    if (R_FAILED(result))
        return result;

    NsApplicationControlData *cached = malloc(sizeof *cached);
    NsApplicationControlData *installed = malloc(sizeof *installed);
    if (cached && installed) {
        out->rc_cache = read_icon(NsApplicationControlSource_CacheOnly, tid,
                                 cached, &out->cache_bytes);
        out->rc_storage = read_icon(NsApplicationControlSource_StorageOnly, tid,
                                   installed, &out->storage_bytes);
        out->same = out->cache_bytes > 0 && out->cache_bytes == out->storage_bytes &&
                    memcmp(cached->icon, installed->icon, out->cache_bytes) == 0;
    } else {
        out->rc_cache = out->rc_storage = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    }
    free(cached);
    free(installed);
    nsExit();
    return 0;
}

uint32_t o2n_ui_icon_cache_clear(void)
{
    Result result = nsInitialize();
    if (R_SUCCEEDED(result)) {
        Service manager = {0};
        result = nsGetApplicationManagerInterface(&manager);
        if (R_SUCCEEDED(result)) {
            /* Switchbrew documents command 401 as cache invalidation. */
            result = serviceDispatch(&manager, 401);
            serviceClose(&manager);
        }
        nsExit();
    }
    return result;
}
