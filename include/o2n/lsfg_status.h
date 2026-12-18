#ifndef O2N_LSFG_STATUS_H
#define O2N_LSFG_STATUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_LSFG_STATUS_PATH "sdmc:/switch/ounce2nx/lsfg/status.ini"

typedef enum o2n_lsfg_state {
    O2N_LSFG_STATE_OFF = 0,
    O2N_LSFG_STATE_ENABLED_AWAITING,
    O2N_LSFG_STATE_WAITING,
    O2N_LSFG_STATE_GENERATING,
    O2N_LSFG_STATE_FALLBACK,
} o2n_lsfg_state_t;

typedef struct o2n_lsfg_status {
    o2n_lsfg_state_t state;
    char reason[48];
    char build_id[24];
    char title_id[24];
    char cache_key[72];
    uint64_t pairs;
    uint64_t generated;
    uint64_t skipped;
    bool partial;
    bool valid;
} o2n_lsfg_status_t;

void o2n_lsfg_status_init(o2n_lsfg_status_t *st);
const char *o2n_lsfg_state_name(o2n_lsfg_state_t s);
bool o2n_lsfg_status_read(const char *path, o2n_lsfg_status_t *st);
bool o2n_lsfg_status_write(const char *path, const o2n_lsfg_status_t *st);
void o2n_lsfg_status_format(const o2n_lsfg_status_t *st,
                            const char *cur_build,
                            const char *cur_title,
                            bool frame_gen_on,
                            char *out,
                            size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif
