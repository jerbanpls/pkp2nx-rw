/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* SDK functions that only a Switch 2 game imports: their names, and our own
   versions of them for the older console. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_S2_NIFM_GENERAL_SERVICE \
    "_ZN2nn4nifm6detail24GetGeneralServicePointerEPNS_2sf13SharedPointerINS1_15IGeneralServiceEEE"
#define O2N_S2_NIFM_CONVERT_V1 \
    "_ZN2nn4nifm6detail37ConvertNetworkProfileDataToNifmFromSfEPNS0_20NetworkProfileDataV2ERKNS1_2sf20NetworkProfileDataV1E"
#define O2N_S2_MOUSE_START "_ZN2nn3hid6detail15InitializeMouseEv" /* returns its result */
#define O2N_S2_PAD_JOY_DUAL "_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj"
#define O2N_S2_PADS_JOY_DUAL "_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj"
#define O2N_S2_EV_NIFM_AVAILABLE "_ZN2nn4nifm18IsNetworkAvailableEv"
#define O2N_S2_EV_NIFM_ADDRESS "_ZN2nn4nifm26GetCurrentPrimaryIpAddressEPNS_6socket6InAddrE"
#define O2N_S2_EV_NTC_RESULT \
    "_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9GetResultEv"
#define O2N_S2_EV_BCAT_RESULT "_ZNK2nn4bcat21DeliveryCacheProgress9GetResultEv"
#define O2N_S2_EV_USER_TIME \
    "_ZN2nn4time23StandardUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE"
#define O2N_S2_EV_NET_TIME \
    "_ZN2nn4time26StandardNetworkSystemClock14GetCurrentTimeEPNS0_9PosixTimeE"
#define O2N_S2_EV_NET_NOW "_ZN2nn4time26StandardNetworkSystemClock3nowEv"
/* Mystery Gift from the user's own gift files (o2n/gift.h): the delivery
   cache's storage, directory and file calls. Installed only while Online
   events is on and the gift folder held at least one file at boot (boot.c). */
#define O2N_S2_GIFT_MOUNT "_ZN2nn4bcat25MountDeliveryCacheStorageEv"
#define O2N_S2_GIFT_UNMOUNT "_ZN2nn4bcat27UnmountDeliveryCacheStorageEv"
#define O2N_S2_GIFT_DIR_NEW "_ZN2nn4bcat22DeliveryCacheDirectoryC1Ev"
#define O2N_S2_GIFT_DIR_END "_ZN2nn4bcat22DeliveryCacheDirectoryD1Ev"
#define O2N_S2_GIFT_DIR_OPEN "_ZN2nn4bcat22DeliveryCacheDirectory4OpenERKNS0_13DirectoryNameE"
#define O2N_S2_GIFT_DIR_READ                                                                       \
    "_ZN2nn4bcat22DeliveryCacheDirectory4ReadEPiPNS0_27DeliveryCacheDirectoryEntryEi"
#define O2N_S2_GIFT_FILE_NEW "_ZN2nn4bcat17DeliveryCacheFileC1Ev"
#define O2N_S2_GIFT_FILE_END "_ZN2nn4bcat17DeliveryCacheFileD1Ev"
#define O2N_S2_GIFT_FILE_OPEN                                                                      \
    "_ZN2nn4bcat17DeliveryCacheFile4OpenERKNS0_13DirectoryNameERKNS0_8FileNameE"
#define O2N_S2_GIFT_FILE_OPEN_PATH "_ZN2nn4bcat17DeliveryCacheFile4OpenEPKc"
#define O2N_S2_GIFT_FILE_READ "_ZN2nn4bcat17DeliveryCacheFile4ReadEPmlPvm"
#define O2N_S2_GIFT_FILE_SIZE "_ZN2nn4bcat17DeliveryCacheFile7GetSizeEv"

/* What the stand-ins use of the SDK: addresses in the game's own modules, 0 where
   no module has the function. */
typedef struct {
    uint64_t nifm_general_service;
    uint64_t nifm_convert_v1;
    uint64_t user_time;
    const uint32_t *user_time_code; /* the same function, where it can be read */
} O2nS2Sdk;

/* Once, before the game runs. online and clock_date: the settings. */
void o2n_s2_start(const O2nS2Sdk *sdk, bool online, uint32_t clock_date);

/* ---- multiplayer and controllers (stpl) ---- */

uint64_t o2n_s2_stpl_memory_size(int type, int mode, int n);
uint32_t o2n_s2_stpl_initialize(int type, int mode, void *work, size_t size);
void o2n_s2_stpl_finalize(void);
/* screens and windows of players */
void o2n_s2_stpl_create_displays(int n);
void *o2n_s2_stpl_native_window(int guest);
void o2n_s2_stpl_connection_state(uint32_t *state);
/* what controllers are accepted */
void o2n_s2_stpl_set_styles(uint32_t styles);
void o2n_s2_stpl_set_hold(uint32_t hold);
void o2n_s2_stpl_set_features(uint32_t features);
/* a matchmaking session */
uint32_t o2n_s2_stpl_open_matchmake(void *session, const void *config);
void o2n_s2_stpl_close_session(void);
/* the controller of a player */
uint32_t o2n_s2_stpl_pad_styles(const void *id);
int o2n_s2_stpl_pad_states(void *out, int n, const void *id);
uint32_t o2n_s2_stpl_guest_hold(void);

/* ---- controller motor service (jcms) ---- */

void o2n_s2_jcms_initialize(void *work, size_t size);
void o2n_s2_jcms_finalize(void);
uint32_t o2n_s2_jcms_handle(const uint32_t *id, const uint32_t *type);
/* by handle */
void o2n_s2_jcms_start(const uint32_t *handle);
void o2n_s2_jcms_stop(const uint32_t *handle);
void o2n_s2_jcms_state(void *out, const uint32_t *handle);
/* several at once */
int o2n_s2_jcms_states(void *out, int n, const uint32_t *handle);

/* ---- the controllers used as mice (nmouse): usb_mouse.c ---- */

void o2n_s2_nmouse_initialize(void *work, size_t size, int w, int h);
void o2n_s2_nmouse_finalize(void);
/* which devices count */
void o2n_s2_nmouse_sources(uint32_t types);
bool o2n_s2_nmouse_merged(uint64_t *out);
int o2n_s2_nmouse_handles(void *out, int n, uint32_t id);
/* of one handle */
bool o2n_s2_nmouse_types(uint32_t *out, uint64_t handle);
bool o2n_s2_nmouse_states(int *count, void *out, int n, uint64_t handle);
void o2n_s2_nmouse_config(const void *config);
/* The state of two detached Joy-Cons, with the clicks of the mouse. */
void o2n_s2_npad_joy_dual(void *out, const uint32_t *id);

/* ---- network status (nifm) ---- */

uint32_t o2n_s2_nifm_current_profile(void *out);

/* ---- clock ---- */

/* shift and speed of the time the game is told */
int64_t o2n_s2_clock_offset(void);
void o2n_s2_set_clock_offset(int64_t seconds);
/* in percent */
bool o2n_s2_set_clock_rate(uint32_t percent);
uint32_t o2n_s2_clock_rate(void);
bool o2n_s2_clock_live(void);
/* ---- online events ---- */

bool o2n_s2_nifm_available(void);
void o2n_s2_nifm_set_ip(uint32_t ip);
uint32_t o2n_s2_nifm_address(uint32_t *out);
/* results of the game's time and delivery tasks */
uint32_t o2n_s2_ntc_result(void *task);
uint32_t o2n_s2_bcat_result(const void *progress);
/* the delivery cache served from the gift folder */
uint32_t o2n_s2_gift_mount(void);
void o2n_s2_gift_unmount(void);
/* a directory object */
void o2n_s2_gift_dir_new(void *self);
void o2n_s2_gift_dir_end(void *self);
/* list it */
uint32_t o2n_s2_gift_dir_open(void *self, const char *name);
uint32_t o2n_s2_gift_dir_read(void *self, int32_t *out, void *entries, int32_t max);
/* a file object */
void o2n_s2_gift_file_new(void *self);
void o2n_s2_gift_file_end(void *self);
/* by names or by path */
uint32_t o2n_s2_gift_file_open(void *self, const char *dir, const char *file);
uint32_t o2n_s2_gift_file_open_path(void *self, const char *path);
/* its contents */
uint32_t o2n_s2_gift_file_read(void *self, uint64_t *out, int64_t offset, void *buf, uint64_t size);
int64_t o2n_s2_gift_file_size(void *self);
/* the user and network clocks, in seconds */
uint32_t o2n_s2_user_time(int64_t *out);
int64_t o2n_s2_console_now(void);
uint32_t o2n_s2_net_time(int64_t *out);
int64_t o2n_s2_net_now(void);
