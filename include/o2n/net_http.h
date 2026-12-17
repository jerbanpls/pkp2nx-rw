/* Optional HTTP reply parser for self-hosted Cloud Islands time sync
 * (net_http_parse.c; tested on host via tools/host/net_http_test). */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_ISLAND_PORT 8080
#define O2N_ISLAND_PATH "/pkp/island-time"

/* Results of o2n_http_parse_reply. */
enum {
    O2N_HTTP_OK = 0,
    O2N_HTTP_NEED_MORE = -1, /* headers or body not all here yet (truncated if the peer closed) */
    O2N_HTTP_MALFORMED = -2, /* no valid status line / bad Content-Length */
    O2N_HTTP_STATUS = -3,    /* status is not 200 (*status set) */
    O2N_HTTP_FIELDS = -4,    /* body lacks now / offset / version, or a value is out of range */
    O2N_HTTP_NET = -5,       /* socket init, connect, send or recv failed or timed out */
};

/* Pure parser (no I/O; net_http_parse.c): one reply of buf[0..len). On OK
   fills *now, *offset, *version from the JSON body {"now":N,"offset":N,
   "version":N}; *status is set whenever a status line was read. */
int o2n_http_parse_reply(const char *buf, size_t len, int *status, int64_t *now,
                         int64_t *offset, uint32_t *version);

#ifdef __cplusplus
}
#endif
