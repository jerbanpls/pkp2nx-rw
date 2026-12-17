/* The island time reply parser (o2n/net_http.h). Pure: no libnx, no newlib
   state, so tools/host/net_http_test builds it on the PC. */
#include <stdint.h>
#include <string.h>

#include "o2n/net_http.h"

static int lc(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

/* The integer after "key": in body[0..n), optional minus, digits only. */
static int json_int(const char *body, size_t n, const char *key, int64_t *out)
{
    size_t kl = strlen(key);
    for (size_t i = 0; i + kl + 2 < n; i++) {
        if (body[i] != '"' || memcmp(body + i + 1, key, kl) != 0 || body[i + 1 + kl] != '"') {
            continue;
        }
        size_t p = i + kl + 2;
        while (p < n && (body[p] == ' ' || body[p] == '\t')) p++;
        if (p >= n || body[p] != ':') {
            continue;
        }
        p++;
        while (p < n && (body[p] == ' ' || body[p] == '\t')) p++;
        int neg = 0;
        if (p < n && body[p] == '-') {
            neg = 1;
            p++;
        }
        size_t d0 = p;
        uint64_t v = 0;
        while (p < n && body[p] >= '0' && body[p] <= '9') {
            if (v > (UINT64_MAX - 9) / 10 || v * 10 + (uint64_t)(body[p] - '0') > (uint64_t)INT64_MAX) {
                return -1;
            }
            v = v * 10 + (uint64_t)(body[p] - '0');
            p++;
        }
        if (p == d0) {
            return -1;
        }
        *out = neg ? -(int64_t)v : (int64_t)v;
        return 0;
    }
    return -1;
}

int o2n_http_parse_reply(const char *buf, size_t len, int *status, int64_t *now,
                         int64_t *offset, uint32_t *version)
{
    /* Header end. */
    size_t he = 0;
    for (size_t i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
            he = i + 4;
            break;
        }
    }
    /* Status line "HTTP/1.x NNN". */
    if (len < 12 && !he) {
        return memcmp(buf, "HTTP/1.", len < 7 ? len : 7) == 0 ? O2N_HTTP_NEED_MORE : O2N_HTTP_MALFORMED;
    }
    if (memcmp(buf, "HTTP/1.", 7) != 0 || buf[8] != ' ' || buf[9] < '0' || buf[9] > '9' ||
        buf[10] < '0' || buf[10] > '9' || buf[11] < '0' || buf[11] > '9') {
        return O2N_HTTP_MALFORMED;
    }
    int st = (buf[9] - '0') * 100 + (buf[10] - '0') * 10 + (buf[11] - '0');
    if (status) {
        *status = st;
    }
    if (!he) {
        return O2N_HTTP_NEED_MORE;
    }
    if (st != 200) {
        return O2N_HTTP_STATUS;
    }
    /* Content-Length, if any. */
    int64_t cl = -1;
    for (size_t i = 0; i < he;) {
        size_t e = i;
        while (e + 1 < he && !(buf[e] == '\r' && buf[e + 1] == '\n')) e++;
        static const char name[] = "content-length:";
        size_t nl = sizeof(name) - 1;
        if (e - i > nl) {
            size_t k = 0;
            while (k < nl && lc((unsigned char)buf[i + k]) == name[k]) k++;
            if (k == nl) {
                size_t p = i + nl;
                while (p < e && (buf[p] == ' ' || buf[p] == '\t')) p++;
                int64_t v = 0;
                size_t d0 = p;
                while (p < e && buf[p] >= '0' && buf[p] <= '9' && v < 100000000) {
                    v = v * 10 + (buf[p] - '0');
                    p++;
                }
                if (p == d0 || p != e) {
                    return O2N_HTTP_MALFORMED;
                }
                cl = v;
            }
        }
        i = e + 2;
    }
    size_t have = len - he;
    size_t bn = have;
    if (cl >= 0) {
        if (have < (size_t)cl) {
            return O2N_HTTP_NEED_MORE;
        }
        bn = (size_t)cl;
    }
    int64_t n = 0, o = 0, v = 0;
    if (json_int(buf + he, bn, "now", &n) || json_int(buf + he, bn, "offset", &o) ||
        json_int(buf + he, bn, "version", &v) || v < 0 || v > (int64_t)UINT32_MAX) {
        /* A body with no Content-Length may still be arriving. */
        return cl < 0 && bn == 0 ? O2N_HTTP_NEED_MORE : O2N_HTTP_FIELDS;
    }
    *now = n;
    *offset = o;
    *version = (uint32_t)v;
    return O2N_HTTP_OK;
}
