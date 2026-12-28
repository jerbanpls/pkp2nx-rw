/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Which service object a message goes to, so that its command number means something. */
/* the interfaces followed */
typedef enum {
    O2N_IF_NONE = 0, /* not one of them */
    /* am */
    O2N_IF_AM_SERVICE,
    O2N_IF_AM_PROXY,
    O2N_IF_AM_COMMON_STATE,
    O2N_IF_AM_SELF,
    O2N_IF_AM_WINDOW,
    O2N_IF_AM_AUDIO,
    O2N_IF_AM_DISPLAY,
    O2N_IF_AM_WINDING,
    O2N_IF_AM_APP_FUNCS,
    O2N_IF_AM_DEBUG,
    O2N_IF_AM_PERFORMANCE,
    O2N_IF_AM_GFX_SCALING,
    /* its library applets */
    O2N_IF_AM_APPLET_CREATOR,
    O2N_IF_AM_LA_ACCESSOR,
    O2N_IF_AM_STORAGE,
    O2N_IF_AM_STORAGE_ACCESSOR,
    /* fsp-srv */
    O2N_IF_FS_PROXY,
    O2N_IF_FS_ROM_STORAGE,
    O2N_IF_LDN_CREATOR,
    O2N_IF_LDN_USER,
    O2N_IF_ACC_ROOT,
    O2N_IF_ACC_MANAGER,
    O2N_IF_ACC_ASYNC,
    O2N_IF_ACC_LICENSE_ASYNC,
    O2N_IF_ACC_HOME_ASYNC, /* done at once, for a home server */
    O2N_IF_SSL_ROOT,
    O2N_IF_SSL_CONTEXT,
    O2N_IF_SSL_CONNECTION,
    O2N_IF_FS_FILESYSTEM,
    O2N_IF_FS_FILE,
    O2N_IF_COUNT
} O2nIface;

/* whose command it is */
typedef enum {
    O2N_CMD_UNCLASSIFIED, /* in no table; it goes to the service */
    O2N_CMD_SWITCH1,      /* this console has it */
    O2N_CMD_SWITCH2,      /* only a Switch 2 has it */
    O2N_CMD_RUNTIME
} O2nCmdClass;

/* one interface */
typedef struct {
    const char *name;                /* "?": not one of them */
    const char *service;             /* the one it is the root of; NULL: none */
    const struct O2nIfaceSpan *spans; /* its commands (iface.c) */
    uint16_t n_spans;
    bool local;                      /* exists only in the runtime */
} O2nIfaceDesc;

/* one of its commands */
typedef struct {
    O2nCmdClass whose;
    O2nIface opens;                  /* the object it returns; O2N_IF_NONE: none known */
} O2nIfaceCmd;

const O2nIfaceDesc *o2n_iface(O2nIface k); /* never NULL */
O2nIfaceCmd o2n_iface_cmd(O2nIface k, uint32_t cmd);
O2nIface o2n_iface_root(const char *service); /* by the service's name */
