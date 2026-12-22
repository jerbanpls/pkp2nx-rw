/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_ISLAND_PORT 8080
#define O2N_ISLAND_PATH "/pkp/island-time"

enum {
    O2N_HTTP_OK = 0,
    O2N_HTTP_NEED_MORE = -1,
    O2N_HTTP_MALFORMED = -2,
    O2N_HTTP_STATUS = -3,
    O2N_HTTP_FIELDS = -4,
    O2N_HTTP_NET = -5
};

int o2n_http_parse_reply(const char *buf, size_t len, int *status,
                         int64_t *now, int64_t *offset, uint32_t *version);

#ifdef __cplusplus
}
#endif
