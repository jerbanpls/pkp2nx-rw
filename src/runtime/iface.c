/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What the console's service interfaces are: constant data, asked on the game's threads
   at each request. */

#include "o2n/iface.h"

#include "o2n/util.h"

/* Commands first to last, in rising order: whose they are in the low byte of `what`, and
   above it the interface of the object that each of them returns, if it is one. */
typedef struct O2nIfaceSpan {
    uint16_t first, last, what;
} Span;
#define GIVES(name) (O2N_IF_##name << 8)

enum {
    S1 = O2N_CMD_SWITCH1,
    S2 = O2N_CMD_SWITCH2,
    OURS = O2N_CMD_RUNTIME,
    ANY = O2N_CMD_UNCLASSIFIED, /* only the object is known */
};

static const Span k_am_service[] = {{0, 0, S1 | GIVES(AM_PROXY)}, {10, 10, S2}, {2000, 2000, S2}};
static const Span k_am_proxy[] = {
    {0, 0, S1 | GIVES(AM_COMMON_STATE)}, {1, 1, S1 | GIVES(AM_SELF)}, {2, 2, S1 | GIVES(AM_WINDOW)},
    {3, 3, S1 | GIVES(AM_AUDIO)}, {4, 4, S1 | GIVES(AM_DISPLAY)}, {10, 10, S1 | GIVES(AM_WINDING)},
    {11, 11, S1 | GIVES(AM_APPLET_CREATOR)}, {20, 20, S1 | GIVES(AM_APP_FUNCS)},
    {40, 40, S2 | GIVES(AM_PERFORMANCE)}, {60, 60, S2 | GIVES(AM_GFX_SCALING)},
    {1000, 1000, S1 | GIVES(AM_DEBUG)},
};
static const Span k_am_common_state[] = {
    {0, 15, S1}, {20, 20, S1}, {30, 32, S1}, {40, 40, S1}, {50, 55, S1}, {59, 68, S1},
    {80, 80, S1}, {90, 91, S1}, {100, 100, S1}, {110, 110, S1}, {120, 120, S1}, {130, 130, S1},
    {200, 200, S1}, {300, 300, S1}, {310, 310, S1}, {320, 320, S1}, {400, 401, S1},
    {500, 503, S1}, {600, 600, S1}, {610, 611, S1}, {650, 651, S2}, {900, 900, S1},
    {910, 910, S1}, {1000, 1005, S1}, {2000, 2000, S2}, {2010, 2010, S2},
};
static const Span k_am_self[] = {
    {0, 4, S1}, {9, 24, S1}, {40, 46, S1}, {50, 51, S1}, {60, 73, S1}, {80, 80, S1}, {90, 91, S1},
    {100, 100, S1}, {110, 110, S1}, {120, 120, S1}, {130, 130, S1}, {200, 200, S1},
    {210, 211, S1}, {220, 221, S1}, {230, 230, S1}, {240, 240, S1}, {1000, 1000, S1},
    {2000, 2000, S2}, {2100, 2100, S2}, {2200, 2200, S2}, {2300, 2300, S2}, {2400, 2402, S2},
};
static const Span k_am_window[] = {{0, 2, S1}, {10, 12, S1}, {20, 21, S1}};
static const Span k_am_audio[] = {{0, 5, S1}};
static const Span k_am_display[] = {{0, 18, S1}, {20, 28, S1}};
static const Span k_am_winding[] = {
    {0, 0, S1}, {11, 11, S1}, {21, 23, S1}, {30, 30, S1}, {40, 41, S1},
};
static const Span k_am_applet_creator[] = {
    {0, 0, S1 | GIVES(AM_LA_ACCESSOR)}, {1, 2, S1}, {3, 3, S1 | GIVES(AM_LA_ACCESSOR)},
    {10, 12, S1 | GIVES(AM_STORAGE)},
};
static const Span k_am_app_funcs[] = {
    {1, 1, S1}, {10, 15, S1}, {20, 37, S1}, {40, 40, S1}, {50, 50, S1}, {60, 60, S1},
    {65, 68, S1}, {70, 72, S1}, {80, 80, S1}, {90, 90, S1}, {100, 102, S1}, {110, 113, S1},
    {120, 124, S1}, {130, 131, S1}, {140, 141, S1}, {150, 151, S1}, {160, 160, S1},
    {170, 170, S1}, {180, 181, S1}, {190, 190, S1}, {200, 200, S1}, {210, 210, S1},
    {220, 220, S1}, {230, 230, S2}, {300, 300, S1}, {310, 310, S1}, {320, 320, S1},
    {321, 321, S2}, {330, 330, S1}, {500, 500, S1}, {1000, 1001, S1},
};
static const Span k_am_debug[] = {
    {0, 1, S1}, {10, 10, S1}, {20, 20, S1}, {30, 31, S1}, {40, 40, S1}, {50, 53, S1},
    {100, 101, S1}, {110, 111, S1}, {120, 122, S1}, {130, 132, S1}, {140, 140, S1},
    {150, 150, S1}, {200, 200, S1}, {210, 210, S1}, {300, 300, S1}, {400, 403, S2},
    {410, 412, S1}, {430, 431, S1}, {900, 900, S1}, {910, 910, S1}, {1000, 1001, S1},
    {2000, 2000, S2}, {10000, 10000, S2},
};
static const Span k_fs_proxy[] = {
    {7, 8, ANY | GIVES(FS_FILESYSTEM)}, {11, 11, ANY | GIVES(FS_FILESYSTEM)},
    {18, 18, ANY | GIVES(FS_FILESYSTEM)}, {31, 31, ANY | GIVES(FS_FILESYSTEM)},
    {51, 53, ANY | GIVES(FS_FILESYSTEM)}, {130, 130, ANY | GIVES(FS_FILESYSTEM)},
    {200, 200, OURS | GIVES(FS_ROM_STORAGE)}, {202, 202, OURS | GIVES(FS_ROM_STORAGE)},
};
static const Span k_am_la_accessor[] = {
    {0, 1, S1}, {10, 10, S1}, {20, 20, S1}, {25, 25, S1}, {30, 30, S1}, {50, 50, S1},
    {60, 60, S1}, {70, 70, S1}, {80, 81, S1}, {90, 90, S1}, {100, 100, S1},
    {101, 101, S1 | GIVES(AM_STORAGE)}, {102, 103, S1}, {104, 104, S1 | GIVES(AM_STORAGE)},
    {105, 106, S1}, {110, 110, S1}, {120, 120, S1}, {150, 150, S1}, {160, 160, S1},
    {170, 170, S1},
};
static const Span k_am_storage[] = {{0, 0, S1 | GIVES(AM_STORAGE_ACCESSOR)}, {1, 1, S1}};
static const Span k_am_storage_accessor[] = {{0, 0, S1}, {10, 11, S1}};
static const Span k_ldn_creator[] = {{0, 0, S1 | GIVES(LDN_USER)}};
static const Span k_ldn_user[] = {
    {0, 5, S1}, {100, 104, S1}, {106, 106, S2}, {200, 209, S1}, {300, 304, S1}, {400, 402, S1},
};
static const Span k_acc_root[] = {
    {0, 5, S1}, {50, 51, S1}, {100, 100, S1}, {101, 101, S1 | GIVES(ACC_MANAGER)}, {102, 103, S1},
    {110, 111, S1}, {120, 120, S1}, {130, 131, S1}, {140, 141, S1}, {150, 150, S1},
    {160, 160, S1},
};
static const Span k_acc_manager[] = {
    {0, 1, S1}, {2, 2, S1 | GIVES(ACC_ASYNC)}, {3, 3, S1}, {130, 130, S1}, {150, 150, S1},
    {160, 160, S1}, {170, 170, S1 | GIVES(ACC_LICENSE_ASYNC)},
};
static const Span k_acc_async[] = {{0, 3, S1}};
static const Span k_acc_license_async[] = {{0, 3, S1}, {100, 100, S1}};
static const Span k_ssl_root[] = {
    {0, 0, S1 | GIVES(SSL_CONTEXT)}, {1, 9, S1}, {100, 100, S1 | GIVES(SSL_CONTEXT)},
    {101, 103, S1},
};
static const Span k_ssl_context[] = {{2, 2, ANY | GIVES(SSL_CONNECTION)}};
static const Span k_fs_filesystem[] = {{0, 7, S1}, {8, 8, S1 | GIVES(FS_FILE)}, {9, 16, S1}};
static const Span k_fs_file[] = {{0, 6, S1}};

#define COMMANDS(list) .spans = list, .n_spans = O2N_ARRAY_SIZE(list)

static const O2nIfaceDesc k_ifaces[O2N_IF_COUNT] = {
    [O2N_IF_NONE] = {.name = "?"},
    [O2N_IF_AM_SERVICE] = {.name = "IApplicationProxyService", .service = "appletOE",
        COMMANDS(k_am_service)},
    [O2N_IF_AM_PROXY] = {.name = "IApplicationProxy", COMMANDS(k_am_proxy)},
    [O2N_IF_AM_COMMON_STATE] = {.name = "ICommonStateGetter", COMMANDS(k_am_common_state)},
    [O2N_IF_AM_SELF] = {.name = "ISelfController", COMMANDS(k_am_self)},
    [O2N_IF_AM_WINDOW] = {.name = "IWindowController", COMMANDS(k_am_window)},
    [O2N_IF_AM_AUDIO] = {.name = "IAudioController", COMMANDS(k_am_audio)},
    [O2N_IF_AM_DISPLAY] = {.name = "IDisplayController", COMMANDS(k_am_display)},
    [O2N_IF_AM_WINDING] = {.name = "IProcessWindingController", COMMANDS(k_am_winding)},
    [O2N_IF_AM_APPLET_CREATOR] = {.name = "ILibraryAppletCreator", COMMANDS(k_am_applet_creator)},
    [O2N_IF_AM_APP_FUNCS] = {.name = "IApplicationFunctions", COMMANDS(k_am_app_funcs)},
    [O2N_IF_AM_DEBUG] = {.name = "IDebugFunctions", COMMANDS(k_am_debug)},
    [O2N_IF_AM_PERFORMANCE] = {.name = "IPerformanceFunctions", .local = true},
    [O2N_IF_AM_GFX_SCALING] = {.name = "IGraphicsScalingParametersFunctions", .local = true},
    [O2N_IF_FS_PROXY] = {.name = "IFileSystemProxy", .service = "fsp-srv", COMMANDS(k_fs_proxy)},
    [O2N_IF_FS_ROM_STORAGE] = {.name = "IStorage (RomFS)", .local = true},
    [O2N_IF_AM_LA_ACCESSOR] = {.name = "ILibraryAppletAccessor", COMMANDS(k_am_la_accessor)},
    [O2N_IF_AM_STORAGE] = {.name = "IStorage", COMMANDS(k_am_storage)},
    [O2N_IF_AM_STORAGE_ACCESSOR] = {.name = "IStorageAccessor", COMMANDS(k_am_storage_accessor)},
    [O2N_IF_LDN_CREATOR] = {.name = "IUserServiceCreator", .service = "ldn:u",
        COMMANDS(k_ldn_creator)},
    [O2N_IF_LDN_USER] = {.name = "IUserLocalCommunicationService", COMMANDS(k_ldn_user)},
    [O2N_IF_ACC_ROOT] = {.name = "IAccountServiceForApplication", .service = "acc:u0",
        COMMANDS(k_acc_root)},
    [O2N_IF_ACC_MANAGER] = {.name = "IManagerForApplication", COMMANDS(k_acc_manager)},
    [O2N_IF_ACC_ASYNC] = {.name = "IAsyncContext", COMMANDS(k_acc_async)},
    [O2N_IF_ACC_LICENSE_ASYNC] = {.name = "IAsyncNetworkServiceLicenseKindContext",
        COMMANDS(k_acc_license_async)},
    [O2N_IF_ACC_HOME_ASYNC] = {.name = "IAsyncContext (home server)", .local = true},
    [O2N_IF_SSL_ROOT] = {.name = "ISslService", .service = "ssl:s", COMMANDS(k_ssl_root)},
    [O2N_IF_SSL_CONTEXT] = {.name = "ISslContext", COMMANDS(k_ssl_context)},
    [O2N_IF_SSL_CONNECTION] = {.name = "ISslConnection"},
    [O2N_IF_FS_FILESYSTEM] = {.name = "IFileSystem", COMMANDS(k_fs_filesystem)},
    [O2N_IF_FS_FILE] = {.name = "IFile", COMMANDS(k_fs_file)},
};

const O2nIfaceDesc *o2n_iface(O2nIface k)
{
    return &k_ifaces[(unsigned)k < O2N_IF_COUNT ? k : O2N_IF_NONE];
}

O2nIfaceCmd o2n_iface_cmd(O2nIface k, uint32_t cmd)
{
    const O2nIfaceDesc *d = o2n_iface(k);
    if (d->local) {
        return (O2nIfaceCmd){O2N_CMD_SWITCH2, O2N_IF_NONE};
    }
    const Span *s = d->spans, *const end = s + d->n_spans;
    while (s < end && cmd > s->last) {
        s++;
    }
    if (s == end || cmd < s->first) {
        return (O2nIfaceCmd){O2N_CMD_UNCLASSIFIED, O2N_IF_NONE};
    }
    return (O2nIfaceCmd){(O2nCmdClass)(s->what & 0xFF), (O2nIface)(s->what >> 8)};
}

O2nIface o2n_iface_root(const char *service)
{
    const O2nIfaceDesc *d = k_ifaces + O2N_IF_COUNT - 1;
    while (d != k_ifaces && (!d->service || o2n_strcmp(d->service, service))) {
        d--;
    }
    return (O2nIface)(d - k_ifaces); /* the first one is the unknown one */
}
