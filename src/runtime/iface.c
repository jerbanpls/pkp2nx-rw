/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/iface.h"

#include "o2n/util.h"

typedef struct {
    uint16_t cmd;
    uint8_t iface;
} ChildMap;

typedef struct {
    const char *name;
    bool local;
    const uint16_t *rt;
    uint16_t rt_n;
    const uint16_t *s2;
    uint16_t s2_n;
    const uint16_t *s1;
    uint16_t s1_n;
    const ChildMap *children;
    uint16_t child_n;
} IfaceDesc;

#define LIST(a) (a), (uint16_t)(sizeof(a) / sizeof((a)[0]))
#define NONE    NULL, 0

static const uint16_t s1_am_svc[]  = {0};
static const uint16_t s2_am_svc[]  = {10, 2000};
static const ChildMap ch_am_svc[]  = {{0, O2N_IF_AM_PROXY}};

static const uint16_t s1_am_proxy[] = {0, 1, 2, 3, 4, 10, 11, 20, 1000};
static const uint16_t s2_am_proxy[] = {40, 60};
static const ChildMap ch_am_proxy[] = {
    {0, O2N_IF_AM_COMMON_STATE},   {1, O2N_IF_AM_SELF},        {2, O2N_IF_AM_WINDOW},
    {3, O2N_IF_AM_AUDIO},          {4, O2N_IF_AM_DISPLAY},     {10, O2N_IF_AM_WINDING},
    {11, O2N_IF_AM_APPLET_CREATOR}, {20, O2N_IF_AM_APP_FUNCS}, {1000, O2N_IF_AM_DEBUG},
    {40, O2N_IF_AM_PERFORMANCE},   {60, O2N_IF_AM_GFX_SCALING},
};

static const uint16_t s1_common[] = {
    0,   1,   2,   3,   4,   5,   6,   7,   8,   9,   10,  11,  12,  13,  14,  15,  20,
    30,  31,  32,  40,  50,  51,  52,  53,  54,  55,  59,  60,  61,  62,  63,  64,  65,
    66,  67,  68,  80,  90,  91,  100, 110, 120, 130, 200, 300, 310, 320, 400, 401, 500,
    501, 502, 503, 600, 610, 611, 900, 910, 1000, 1001, 1002, 1003, 1004, 1005,
};
static const uint16_t s2_common[] = {650, 651, 2000, 2010};

static const uint16_t s1_self[] = {
    0,   1,   2,   3,   4,   9,   10,  11,  12,  13,  14,  15,  16,  17,  18,  19,  20,
    21,  22,  23,  24,  40,  41,  42,  43,  44,  45,  46,  50,  51,  60,  61,  62,  63,
    64,  65,  66,  67,  68,  69,  70,  71,  72,  73,  80,  90,  91,  100, 110, 120, 130,
    200, 210, 211, 220, 221, 230, 240, 1000,
};
static const uint16_t s2_self[] = {2000, 2100, 2200, 2300, 2400, 2401, 2402};

static const uint16_t s1_window[]  = {0, 1, 2, 10, 11, 12, 20, 21};
static const uint16_t s1_audio[]   = {0, 1, 2, 3, 4, 5};
static const uint16_t s1_display[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18,
    20, 21, 22, 23, 24, 25, 26, 27, 28,
};
static const uint16_t s1_winding[] = {0, 11, 21, 22, 23, 30, 40, 41};

static const uint16_t s1_la_creator[] = {0, 1, 2, 3, 10, 11, 12};
static const ChildMap ch_la_creator[] = {
    {0, O2N_IF_AM_LA_ACCESSOR}, {3, O2N_IF_AM_LA_ACCESSOR},
    {10, O2N_IF_AM_STORAGE},    {11, O2N_IF_AM_STORAGE},    {12, O2N_IF_AM_STORAGE},
};

static const uint16_t s1_app_funcs[] = {
    1,   10,  11,  12,  13,  14,  15,  20,  21,  22,  23,  24,  25,  26,  27,  28,  29,
    30,  31,  32,  33,  34,  35,  36,  37,  40,  50,  60,  65,  66,  67,  68,  70,  71,
    72,  80,  90,  100, 101, 102, 110, 111, 112, 113, 120, 121, 122, 123, 124, 130, 131,
    140, 141, 150, 151, 160, 170, 180, 181, 190, 200, 210, 220, 300, 310, 320, 330, 500,
    1000, 1001,
};
static const uint16_t s2_app_funcs[] = {230, 321};

static const uint16_t s1_debug[] = {
    0,   1,   10,  20,  30,  31,  40,  50,  51,  52,  53,  100, 101, 110, 111, 120, 121,
    122, 130, 131, 132, 140, 150, 200, 210, 300, 410, 411, 412, 430, 431, 900, 910, 1000,
    1001,
};
static const uint16_t s2_debug[] = {400, 401, 402, 403, 2000, 10000};

static const uint16_t s2_perf[] = {0, 1};
static const uint16_t s2_gfx[]  = {10, 1000, 1010, 1020, 1030, 1040, 1050};

static const uint16_t rt_fs_proxy[] = {200, 202};
static const ChildMap ch_fs_proxy[] = {
    {7, O2N_IF_FS_FILESYSTEM},  {8, O2N_IF_FS_FILESYSTEM},   {11, O2N_IF_FS_FILESYSTEM},
    {18, O2N_IF_FS_FILESYSTEM}, {31, O2N_IF_FS_FILESYSTEM},  {51, O2N_IF_FS_FILESYSTEM},
    {52, O2N_IF_FS_FILESYSTEM}, {53, O2N_IF_FS_FILESYSTEM},  {130, O2N_IF_FS_FILESYSTEM},
    {200, O2N_IF_FS_ROM_STORAGE}, {202, O2N_IF_FS_ROM_STORAGE},
};

static const uint16_t s2_fs_rom[] = {0, 1, 2, 3, 4, 5};

static const uint16_t s1_la_acc[] = {
    0, 1, 10, 20, 25, 30, 50, 60, 70, 80, 81, 90, 100, 101, 102, 103, 104, 105, 106,
    110, 120, 150, 160, 170,
};
static const ChildMap ch_la_acc[] = {{101, O2N_IF_AM_STORAGE}, {104, O2N_IF_AM_STORAGE}};

static const uint16_t s1_storage[] = {0, 1};
static const ChildMap ch_storage[] = {{0, O2N_IF_AM_STORAGE_ACCESSOR}};
static const uint16_t s1_st_acc[]  = {0, 10, 11};

static const uint16_t s1_ldn_cr[] = {0};
static const ChildMap ch_ldn_cr[] = {{0, O2N_IF_LDN_USER}};
static const uint16_t s1_ldn_u[]  = {
    0, 1, 2, 3, 4, 5, 100, 101, 102, 103, 104,
    200, 201, 202, 203, 204, 205, 206, 207, 208, 209,
    300, 301, 302, 303, 304, 400, 401, 402,
};
static const uint16_t s2_ldn_u[] = {106};

static const uint16_t s1_acc_r[] = {
    0, 1, 2, 3, 4, 5, 50, 51, 100, 101, 102, 103, 110, 111, 120, 130, 131, 140, 141, 150, 160,
};
static const ChildMap ch_acc_r[] = {{101, O2N_IF_ACC_MANAGER}};
static const uint16_t s1_acc_m[] = {0, 1, 2, 3, 130, 150, 160, 170};
static const ChildMap ch_acc_m[] = {
    {2, O2N_IF_ACC_ASYNC},
    {170, O2N_IF_ACC_LICENSE_ASYNC},
};
static const uint16_t s1_acc_a[]  = {0, 1, 2, 3};
static const uint16_t s1_acc_la[] = {0, 1, 2, 3, 100};

static const uint16_t s1_ssl_r[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 100, 101, 102, 103};
static const ChildMap ch_ssl_r[] = {{0, O2N_IF_SSL_CONTEXT}, {100, O2N_IF_SSL_CONTEXT}};
static const ChildMap ch_ssl_c[] = {{2, O2N_IF_SSL_CONNECTION}};

static const uint16_t s1_fs_fs[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
};
static const ChildMap ch_fs_fs[] = {{8, O2N_IF_FS_FILE}};
static const uint16_t s1_fs_f[]  = {0, 1, 2, 3, 4, 5, 6};

static const IfaceDesc g_table[O2N_IF_COUNT] = {
    [O2N_IF_NONE]               = {"?", false, NONE, NONE, NONE, NONE},
    [O2N_IF_AM_SERVICE]         = {"IApplicationProxyService", false, NONE, LIST(s2_am_svc),
                                   LIST(s1_am_svc), LIST(ch_am_svc)},
    [O2N_IF_AM_PROXY]           = {"IApplicationProxy", false, NONE, LIST(s2_am_proxy),
                                   LIST(s1_am_proxy), LIST(ch_am_proxy)},
    [O2N_IF_AM_COMMON_STATE]    = {"ICommonStateGetter", false, NONE, LIST(s2_common),
                                   LIST(s1_common), NONE},
    [O2N_IF_AM_SELF]            = {"ISelfController", false, NONE, LIST(s2_self),
                                   LIST(s1_self), NONE},
    [O2N_IF_AM_WINDOW]          = {"IWindowController", false, NONE, NONE, LIST(s1_window), NONE},
    [O2N_IF_AM_AUDIO]           = {"IAudioController", false, NONE, NONE, LIST(s1_audio), NONE},
    [O2N_IF_AM_DISPLAY]         = {"IDisplayController", false, NONE, NONE, LIST(s1_display), NONE},
    [O2N_IF_AM_WINDING]         = {"IProcessWindingController", false, NONE, NONE,
                                   LIST(s1_winding), NONE},
    [O2N_IF_AM_APPLET_CREATOR]  = {"ILibraryAppletCreator", false, NONE, NONE,
                                   LIST(s1_la_creator), LIST(ch_la_creator)},
    [O2N_IF_AM_APP_FUNCS]       = {"IApplicationFunctions", false, NONE, LIST(s2_app_funcs),
                                   LIST(s1_app_funcs), NONE},
    [O2N_IF_AM_DEBUG]           = {"IDebugFunctions", false, NONE, LIST(s2_debug), LIST(s1_debug),
                                   NONE},
    [O2N_IF_AM_PERFORMANCE]     = {"IPerformanceFunctions", true, NONE, LIST(s2_perf), NONE, NONE},
    [O2N_IF_AM_GFX_SCALING]     = {"IGraphicsScalingParametersFunctions", true, NONE, LIST(s2_gfx),
                                   NONE, NONE},
    [O2N_IF_FS_PROXY]           = {"IFileSystemProxy", false, LIST(rt_fs_proxy), NONE, NONE,
                                   LIST(ch_fs_proxy)},
    [O2N_IF_FS_ROM_STORAGE]     = {"IStorage (RomFS)", true, NONE, LIST(s2_fs_rom), NONE, NONE},
    [O2N_IF_AM_LA_ACCESSOR]     = {"ILibraryAppletAccessor", false, NONE, NONE, LIST(s1_la_acc),
                                   LIST(ch_la_acc)},
    [O2N_IF_AM_STORAGE]         = {"IStorage", false, NONE, NONE, LIST(s1_storage),
                                   LIST(ch_storage)},
    [O2N_IF_AM_STORAGE_ACCESSOR] = {"IStorageAccessor", false, NONE, NONE, LIST(s1_st_acc), NONE},
    [O2N_IF_LDN_CREATOR]        = {"IUserServiceCreator", false, NONE, NONE, LIST(s1_ldn_cr),
                                   LIST(ch_ldn_cr)},
    [O2N_IF_LDN_USER]           = {"IUserLocalCommunicationService", false, NONE, LIST(s2_ldn_u),
                                   LIST(s1_ldn_u), NONE},
    [O2N_IF_ACC_ROOT]           = {"IAccountServiceForApplication", false, NONE, NONE,
                                   LIST(s1_acc_r), LIST(ch_acc_r)},
    [O2N_IF_ACC_MANAGER]        = {"IManagerForApplication", false, NONE, NONE, LIST(s1_acc_m),
                                   LIST(ch_acc_m)},
    [O2N_IF_ACC_ASYNC]          = {"IAsyncContext", false, NONE, NONE, LIST(s1_acc_a), NONE},
    [O2N_IF_ACC_LICENSE_ASYNC]  = {"IAsyncNetworkServiceLicenseKindContext", false, NONE, NONE,
                                   LIST(s1_acc_la), NONE},
    [O2N_IF_SSL_ROOT]           = {"ISslService", false, NONE, NONE, LIST(s1_ssl_r),
                                   LIST(ch_ssl_r)},
    [O2N_IF_SSL_CONTEXT]        = {"ISslContext", false, NONE, NONE, NONE, LIST(ch_ssl_c)},
    [O2N_IF_SSL_CONNECTION]     = {"ISslConnection", false, NONE, NONE, NONE, NONE},
    [O2N_IF_FS_FILESYSTEM]      = {"IFileSystem", false, NONE, NONE, LIST(s1_fs_fs),
                                   LIST(ch_fs_fs)},
    [O2N_IF_FS_FILE]            = {"IFile", false, NONE, NONE, LIST(s1_fs_f), NONE},
};

static const IfaceDesc *desc_of(O2nIface k)
{
    if ((unsigned)k >= O2N_IF_COUNT)
        return &g_table[O2N_IF_NONE];
    return &g_table[k];
}

static bool has_cmd(const uint16_t *arr, uint16_t n, uint32_t cmd)
{
    for (uint16_t i = 0; i < n; ++i) {
        if (arr[i] == cmd)
            return true;
    }
    return false;
}

const char *o2n_iface_name(O2nIface k)
{
    return desc_of(k)->name;
}

bool o2n_iface_local(O2nIface k)
{
    return desc_of(k)->local;
}

O2nCmdClass o2n_iface_classify(O2nIface k, uint32_t cmd)
{
    const IfaceDesc *d = desc_of(k);
    if (has_cmd(d->rt, d->rt_n, cmd))
        return O2N_CMD_RUNTIME;
    if (d->local || has_cmd(d->s2, d->s2_n, cmd))
        return O2N_CMD_SWITCH2;
    if (has_cmd(d->s1, d->s1_n, cmd))
        return O2N_CMD_SWITCH1;
    return O2N_CMD_UNCLASSIFIED;
}

O2nIface o2n_iface_child(O2nIface k, uint32_t cmd)
{
    const IfaceDesc *d = desc_of(k);
    for (uint16_t i = 0; i < d->child_n; ++i) {
        if (d->children[i].cmd == cmd)
            return (O2nIface)d->children[i].iface;
    }
    return O2N_IF_NONE;
}

O2nIface o2n_iface_root(const char *service)
{
    if (o2n_strcmp(service, "appletOE") == 0)
        return O2N_IF_AM_SERVICE;
    if (o2n_strcmp(service, "fsp-srv") == 0)
        return O2N_IF_FS_PROXY;
    if (o2n_strcmp(service, "ldn:u") == 0)
        return O2N_IF_LDN_CREATOR;
    if (o2n_strcmp(service, "acc:u0") == 0)
        return O2N_IF_ACC_ROOT;
    if (o2n_strcmp(service, "ssl:s") == 0)
        return O2N_IF_SSL_ROOT;
    return O2N_IF_NONE;
}
