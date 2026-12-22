/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/iface.h"
#include "o2n/sdroot.h"

#define O2N_IPC_MAX_HANDLES 8
#define O2N_IPC_NAME_MAX 24
#define O2N_CLOUD_CA_PATH o2n_sd_cloud_ca_path()
#define O2N_IPC_AOC_MAX 16
#define O2N_KBD_GEN2_SIZE 0x530u

#define O2N_FS_RC(desc) (2u | ((uint32_t)(desc) << 9))
#define O2N_FS_RC_TARGET_NOT_FOUND O2N_FS_RC(1002)
#define O2N_FS_RC_OUT_OF_RANGE O2N_FS_RC(3005)
#define O2N_FS_RC_INVALID_OFFSET O2N_FS_RC(6061)
#define O2N_FS_RC_NULLPTR_ARGUMENT O2N_FS_RC(6063)

#define O2N_IPC_LOCAL_ID_BASE 0x4F320000u
#define O2N_IPC_KERNEL_SESSION_CLOSED 0xf601u

enum {
    O2N_IPC_REQUEST = 0,
    O2N_IPC_RESPONSE_CMIF = 1,
    O2N_IPC_RESPONSE_TIPC = 2
};

typedef struct {
    uint32_t type;
    bool tipc;
    bool cmif;
    bool control;
    bool domain;
    uint8_t domain_cmd;
    uint32_t object_id;
    uint32_t num_in_objects;
    uint32_t in_objects[4];
    uint32_t num_out_objects;
    uint32_t cmd;
    uint32_t result;
    bool send_pid;
    uint32_t num_copy;
    uint32_t num_move;
    uint32_t handles[O2N_IPC_MAX_HANDLES];
    const uint8_t *payload;
    size_t payload_size;
    uint32_t num_recv;
    uint64_t recv_addr;
    uint64_t recv_size;
    uint8_t recv_mode;
    uint32_t recv_desc;
} O2nIpcMsg;

typedef uint32_t (*O2nIpcSendFn)(void *ctx, uint32_t handle, void *msg, size_t cap);

typedef struct {
    uint32_t handle;
    char name[O2N_IPC_NAME_MAX];
    uint8_t svc, kind; /* of the session (src/runtime/ipc_priv.h) */
    bool parsed;
    O2nIpcMsg req;
    bool sm_get;
    char sm_name[9];
    int32_t sent_as;
    bool arg_changed;
    O2nIface iface;
    bool local;
    bool dump;
    bool aud_open;
    bool fs;
    bool fs_get_size;
    bool told; /* the request was logged, so its answer is too */
    uint32_t local_kernel_rc;
    O2nIpcSendFn send;
    void *send_ctx;
    uint32_t result;
    uint32_t streak;
    uint64_t buf_off;
    uint64_t buf_addr;
    uint64_t buf_size;
    uint64_t ldn_out;
    uint64_t ldn_out_size;
    void *scratch;
} O2nIpcCall;

typedef struct {
    uint64_t size;
    uint32_t (*read)(uint32_t slot, uint64_t offset, uint64_t addr, uint64_t size);
    uint32_t slot;
} O2nIpcRomStorage;

typedef struct {
    uint32_t cmd;
    uint64_t arg[4];
    uint64_t out;
} O2nIpcRoReq;

typedef uint32_t (*O2nIpcFn)(void *ctx);
typedef uint32_t (*O2nIpcRunFn)(O2nIpcFn fn, void *ctx, uint32_t timeout_ms);

typedef struct {
    uint8_t utf8;
    uint8_t newline;
    uint8_t blur;
    uint8_t text_check;
    uint32_t text_off;
    uint32_t text_len;
    uint32_t dict_entries;
} O2nKbdFix;

int o2n_ipc_parse(const void *msg, size_t cap, int mode, O2nIpcMsg *out);
void o2n_ipc_set_recv_size(void *msg, const O2nIpcMsg *m, uint64_t size);
bool o2n_ipc_trim_file_read(uint32_t handle, void *msg, size_t cap);
int o2n_ipc_buffers(const void *msg, size_t cap,
                    void (*fn)(void *ctx, uint64_t addr, uint64_t size), void *ctx);
void o2n_ipc_reset(void);
void o2n_ipc_set_bsd_tmem(uint32_t handle, uint64_t size);
void o2n_ipc_set_cloud_ca(const uint8_t *der, size_t size);
void o2n_ipc_name_handle(uint32_t handle, const char *name);
void o2n_ipc_forget(uint32_t handle);
uint32_t o2n_ipc_take_all(uint32_t *out, uint32_t max);
void o2n_ipc_translate(O2nIpcCall *c, void *msg, size_t cap);
bool o2n_ipc_local(O2nIpcCall *c, void *msg, size_t cap,
                   uint32_t *close_out, uint32_t *n_close);
bool o2n_ipc_release_alias(uint32_t handle);
void o2n_ipc_session_census(char *out, size_t outsz, uint32_t *total);
bool o2n_ipc_fs_enter(void);
void o2n_ipc_fs_leave(uint32_t waited_us);
void o2n_ipc_fs_stats(uint64_t *sent, uint64_t *waited, uint32_t *longest_us);
void o2n_ipc_set_rom_storage(const O2nIpcRomStorage *rs);
void o2n_ipc_set_aoc_info(uint64_t app_id, uint64_t base_id);
void o2n_ipc_add_aoc(uint64_t data_id, const O2nIpcRomStorage *rs);
void o2n_ipc_set_event_maker(uint32_t (*make)(bool signaled));
void o2n_ipc_set_ro(O2nIpcFn serve, O2nIpcRunFn run, uint32_t timeout_ms);
void o2n_ipc_set_language(const char *code);
void o2n_ipc_set_system_language(const char *code);
void o2n_ipc_set_vibration_gain(uint32_t percent);
void o2n_ipc_set_local_comm_id(uint64_t id);
void o2n_ipc_set_readable(bool (*fn)(uint64_t addr, uint64_t size));
void o2n_ipc_set_writable(bool (*fn)(uint64_t addr, uint64_t size));
void o2n_ipc_set_scratch(void *(*alloc)(size_t align, size_t size),
                         void (*release)(void *p));
void o2n_ipc_set_commit(uint32_t (*fn)(uint64_t addr, uint64_t size));
void o2n_ipc_album_scale(const uint8_t *src, uint8_t *dst);
bool o2n_ipc_kbd_config_fix(uint8_t *cfg, uint64_t size, O2nKbdFix *f);
void o2n_ipc_set_clock(uint64_t (*ms)(void));
void o2n_ipc_set_focus_hook(void (*fn)(int focus));
bool o2n_ipc_find_object(O2nIface iface, uint32_t *handle, uint32_t *object_id);
void o2n_ipc_handle_name(uint32_t handle, char *out, size_t outsz);
void o2n_ipc_frame_longest(uint64_t *ticks, uint32_t *handle, uint32_t *cmd);
void o2n_ipc_begin(O2nIpcCall *c, uint32_t handle, const void *msg, size_t cap);
void o2n_ipc_end(O2nIpcCall *c, uint32_t kernel_rc, void *msg, size_t cap, int trace_mode);
void o2n_ipc_stats(uint32_t *keys, uint64_t *calls, uint64_t *failures);
void o2n_ipc_log_busiest(void);
int o2n_ipc_operation_mode(void);
