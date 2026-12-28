// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <o2n/sdroot.h>
#include <switch.h>
#include <stdlib.h>
#include <string.h>

/* Each service is opened for one question and closed again, also when the
 * question failed: this app may stay open for hours. */

const char *o2n_ui_root(void)
{
    return o2n_sd_root();
}

/* pm:dmnt is open. Fills in who runs only when all of it is known. */
static Result ask_running(O2nUiApp *app)
{
    uint64_t process, title, own;
    Result rc = pmdmntGetApplicationProcessId(&process);
    if (R_SUCCEEDED(rc))
        rc = pmdmntGetProgramId(&title, process);
    if (R_FAILED(rc))
        return rc;
    app->pid = process;
    app->tid = title;
    app->self = R_SUCCEEDED(svcGetProcessId(&own, CUR_PROCESS_HANDLE)) && own == process;
    return rc;
}

O2nUiApp o2n_ui_running_app(void)
{
    O2nUiApp app = { .rc = pmdmntInitialize() };
    if (R_SUCCEEDED(app.rc)) {
        app.rc = ask_running(&app);
        pmdmntExit();
    }
    return app;
}

uint32_t o2n_ui_end_app(const O2nUiApp *app)
{
    Result rc = pmshellInitialize();
    if (R_FAILED(rc))
        return rc;
    rc = pmshellTerminateProcess(app->pid);
    pmshellExit();
    return rc;
}

bool o2n_ui_address(uint8_t ip[4])
{
    uint32_t address = 0; /* as the network has it: the first number lowest */
    if (R_FAILED(nifmInitialize(NifmServiceType_User)))
        return false;
    const Result rc = nifmGetCurrentIpAddress(&address);
    nifmExit();
    memcpy(ip, &address, 4);
    return R_SUCCEEDED(rc) && address;
}

/* Control data is the NACP with the picture behind it, and ns counts both. */
static O2nUiIconCopy read_icon(NsApplicationControlSource source, uint64_t title,
                               NsApplicationControlData *data)
{
    uint64_t total = 0;
    O2nUiIconCopy copy = {
        .rc = nsGetApplicationControlData(source, title, data, sizeof *data, &total)
    };
    const uint64_t head = offsetof(NsApplicationControlData, icon);
    if (R_SUCCEEDED(copy.rc) && total > head) {
        copy.bytes = total - head;
        if (copy.bytes > sizeof data->icon)
            copy.bytes = sizeof data->icon;
    }
    return copy;
}

O2nUiIcon o2n_ui_icon_compare(uint64_t tid)
{
    O2nUiIcon icon = { .rc = nsInitialize() };
    if (R_FAILED(icon.rc))
        return icon;

    /* over 128 KiB each: too large for the stack */
    NsApplicationControlData *data = malloc(2 * sizeof *data);
    if (data) {
        icon.menu = read_icon(NsApplicationControlSource_CacheOnly, tid, &data[0]);
        icon.installed = read_icon(NsApplicationControlSource_StorageOnly, tid, &data[1]);
        icon.same = icon.menu.bytes && icon.menu.bytes == icon.installed.bytes &&
                    !memcmp(data[0].icon, data[1].icon, icon.menu.bytes);
        free(data);
    } else {
        icon.menu.rc = icon.installed.rc = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    }
    nsExit();
    return icon;
}

/* ns is open. Command 401 of its application manager drops the whole cache (Switchbrew). */
static Result empty_cache(void)
{
    Service manager;
    Result rc = nsGetApplicationManagerInterface(&manager);
    if (R_FAILED(rc))
        return rc;
    rc = serviceDispatch(&manager, 401);
    serviceClose(&manager);
    return rc;
}

uint32_t o2n_ui_icon_cache_clear(void)
{
    Result rc = nsInitialize();
    if (R_FAILED(rc))
        return rc;
    rc = empty_cache();
    nsExit();
    return rc;
}
