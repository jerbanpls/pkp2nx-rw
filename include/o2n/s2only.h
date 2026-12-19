#pragma once

/*
 * Switch 2 SDK features with no Switch 1 service, and SDK calls that need an
 * older Switch 1 command (src/runtime/s2only.c): hook targets for the
 * graphics hook table, which installs every SDK hook.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

uint64_t o2n_s2_stpl_memory_size(int type, int mode, int n);
uint32_t o2n_s2_stpl_initialize(int type, int mode, void *work, size_t size);
void o2n_s2_stpl_finalize(void);
void o2n_s2_stpl_create_displays(int n);
void *o2n_s2_stpl_native_window(int guest);
void o2n_s2_stpl_connection_state(uint32_t *state);
void o2n_s2_stpl_set_styles(uint32_t styles);
void o2n_s2_stpl_set_hold(uint32_t hold);
void o2n_s2_stpl_set_features(uint32_t features);
uint32_t o2n_s2_stpl_open_matchmake(void *session, const void *config);
void o2n_s2_stpl_close_session(void);
uint32_t o2n_s2_stpl_pad_styles(const void *id);
int o2n_s2_stpl_pad_states(void *out, int n, const void *id);
uint32_t o2n_s2_stpl_guest_hold(void);

void o2n_s2_jcms_initialize(void *work, size_t size);
void o2n_s2_jcms_finalize(void);
uint32_t o2n_s2_jcms_handle(const uint32_t *id, const uint32_t *type);
void o2n_s2_jcms_start(const uint32_t *handle);
void o2n_s2_jcms_state(void *out, const uint32_t *handle);
int o2n_s2_jcms_states(void *out, int n, const uint32_t *handle);
void o2n_s2_jcms_stop(const uint32_t *handle);
void o2n_s2_nmouse_initialize(void *work, size_t size, int w, int h);
void o2n_s2_nmouse_finalize(void);
void o2n_s2_nmouse_sources(uint32_t types);
bool o2n_s2_nmouse_merged(uint64_t *out);
int o2n_s2_nmouse_handles(void *out, int n, uint32_t id);
bool o2n_s2_nmouse_types(uint32_t *out, uint64_t handle);
bool o2n_s2_nmouse_states(int *count, void *out, int n, uint64_t handle);
void o2n_s2_nmouse_config(const void *config);

/* nn::nifm: the SDK functions the network profile hook calls. Boot finds
   them by name before the game runs; 0 when the game's SDK lacks one. */
#define O2N_S2_NIFM_GENERAL_SERVICE                                                                \
    "_ZN2nn4nifm6detail24GetGeneralServicePointerEPNS_2sf13SharedPointerINS1_15IGeneralServiceEEE"
#define O2N_S2_NIFM_CONVERT_V1                                                                     \
    "_ZN2nn4nifm6detail37ConvertNetworkProfileDataToNifmFromSfEPNS0_20NetworkProfileDataV2ERKNS1_" \
    "2sf20NetworkProfileDataV1E"
typedef struct {
    uint64_t general_service; /* GetGeneralServicePointer(SharedPointer<IGeneralService>*) */
    uint64_t convert_v1;      /* NetworkProfileDataV2 from sf::NetworkProfileDataV1 */
} O2nS2Nifm;
void o2n_s2_nifm_set_sdk(const O2nS2Nifm *sdk);
/* Whether the four instructions at a proxy thunk are command 5's. */
bool o2n_s2_nifm_is_cmd5(const uint32_t *thunk);
/* nn::nifm::GetCurrentNetworkProfile(NetworkProfileDataV2*) */
uint32_t o2n_s2_nifm_current_profile(void *out);

/* Online events and the game's clock (s2only.c). With online_events the
   game is told what a console with an internet connection is told when it
   asks about one: the network is available, the console has an address, the
   network clock check succeeded, the delivery cache synced (and is empty).
   A request for a connection is not changed: the console, offline, refuses
   it and the game shows its communication error. Nothing goes on the
   network. clock_date (yyyymmdd, 0: the console's clock) moves the game's
   user and network clocks so that they start at noon UTC of that day.

   A hook replaces the SDK's function and the original never runs (hook.h),
   so these answer by themselves and are installed only while the setting
   that needs them is on (boot.c). The ClockSnapshot is not replaced. */
#define O2N_S2_EV_NIFM_AVAILABLE "_ZN2nn4nifm18IsNetworkAvailableEv"
#define O2N_S2_EV_NIFM_ADDRESS "_ZN2nn4nifm26GetCurrentPrimaryIpAddressEPNS_6socket6InAddrE"
#define O2N_S2_EV_NTC_RESULT "_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9GetResultEv"
#define O2N_S2_EV_BCAT_RESULT "_ZNK2nn4bcat21DeliveryCacheProgress9GetResultEv"
#define O2N_S2_EV_USER_TIME "_ZN2nn4time23StandardUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE"
#define O2N_S2_EV_NET_TIME "_ZN2nn4time26StandardNetworkSystemClock14GetCurrentTimeEPNS0_9PosixTimeE"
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
typedef struct {
    uint64_t user_time; /* the SDK's user clock (runtime address) */
    const uint32_t *user_time_code; /* its code words in the module image (0: none) */
} O2nS2Events;
/* The game clock offset in seconds (added to the console's time); any thread.
   clock_date sets the starting offset at the first read of the user clock. */
int64_t o2n_s2_clock_offset(void);
void o2n_s2_set_clock_offset(int64_t seconds);
/* Longer days: the game clock's speed, the day lasting
   percent / 100 times longer (100: normal speed). Starts from the game's time
   now and never goes back (s2clock.h). False when the live clock is off. */
bool o2n_s2_set_clock_rate(uint32_t percent);
uint32_t o2n_s2_clock_rate(void);
/* Whether the user clock function was recognised, so that its hooks are
   always installed (boot.c). */
bool o2n_s2_clock_live(void);
void o2n_s2_events_set(const O2nS2Events *sdk, bool online, uint32_t clock_date);
bool o2n_s2_nifm_available(void);
void o2n_s2_nifm_set_ip(uint32_t ip);
uint32_t o2n_s2_nifm_address(uint32_t *out);
uint32_t o2n_s2_ntc_result(void *task);
uint32_t o2n_s2_bcat_result(const void *progress);
uint32_t o2n_s2_gift_mount(void);
void o2n_s2_gift_unmount(void);
void o2n_s2_gift_dir_new(void *self);
void o2n_s2_gift_dir_end(void *self);
uint32_t o2n_s2_gift_dir_open(void *self, const char *name);
uint32_t o2n_s2_gift_dir_read(void *self, int32_t *out, void *entries, int32_t max);
void o2n_s2_gift_file_new(void *self);
void o2n_s2_gift_file_end(void *self);
uint32_t o2n_s2_gift_file_open(void *self, const char *dir, const char *file);
uint32_t o2n_s2_gift_file_open_path(void *self, const char *path);
uint32_t o2n_s2_gift_file_read(void *self, uint64_t *out, int64_t offset, void *buf, uint64_t size);
int64_t o2n_s2_gift_file_size(void *self);
uint32_t o2n_s2_user_time(int64_t *out);
int64_t o2n_s2_console_now(void);
uint32_t o2n_s2_net_time(int64_t *out);
int64_t o2n_s2_net_now(void);
