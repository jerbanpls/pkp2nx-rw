/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "o2n/net_http.h"

static int lc(int c) {
    return (c >= 'A' && c <= 'Z') ? (c + 32) : c;
}

static int json_int(const char *body, size_t n, const char *key, int64_t *out) {
    size_t klen = strlen(key);
    for (size_t i = 0; i + klen + 2u < n; i++) {
        if (body[i] != '"' || memcmp(body + i + 1u, key, klen) != 0 ||
            body[i + 1u + klen] != '"')
            continue;
        size_t p = i + 2u + klen;
        while (p < n && (body[p] == ' ' || body[p] == '\t')) p++;
        if (p >= n || body[p] != ':') continue;
        p++;
        while (p < n && (body[p] == ' ' || body[p] == '\t')) p++;
        bool neg = false;
        if (p < n && body[p] == '-') { neg = true; p++; }
        uint64_t v = 0;
        size_t digits = 0;
        while (p < n && body[p] >= '0' && body[p] <= '9') {
            uint64_t d = (uint64_t)(body[p] - '0');
            if (v > (UINT64_MAX - 9u) / 10u || v * 10u + d > (uint64_t)INT64_MAX)
                return -1;
            v = v * 10u + d;
            digits++;
            p++;
        }
        if (!digits) return -1;
        *out = neg ? -(int64_t)v : (int64_t)v;
        return 0;
    }
    return -1;
}

int o2n_http_parse_reply(const char *buf, size_t len, int *status,
                         int64_t *now, int64_t *offset, uint32_t *version) {
    size_t he = 0;
    for (size_t i = 0; i + 4u <= len; i++) {
        if (buf[i] == '\r' && buf[i + 1u] == '\n' &&
            buf[i + 2u] == '\r' && buf[i + 3u] == '\n') {
            he = i + 4u;
            break;
        }
    }

    if (len < 12u && !he) {
        size_t chk = len < 7u ? len : 7u;
        return (memcmp(buf, "HTTP/1.", chk) == 0) ? O2N_HTTP_NEED_MORE : O2N_HTTP_MALFORMED;
    }
    if (len < 12u || memcmp(buf, "HTTP/1.", 7u) != 0 || buf[8] != ' ' ||
        buf[9] < '0' || buf[9] > '9' ||
        buf[10] < '0' || buf[10] > '9' ||
        buf[11] < '0' || buf[11] > '9')
        return O2N_HTTP_MALFORMED;

    int st = (buf[9] - '0') * 100 + (buf[10] - '0') * 10 + (buf[11] - '0');
    if (status) *status = st;
    if (!he) return O2N_HTTP_NEED_MORE;
    if (st != 200) return O2N_HTTP_STATUS;

    static const char k_cl[] = "content-length:";
    int64_t cl = -1;
    size_t line = 0;
    while (line < he) {
        size_t end = line;
        while (end + 1u < he && !(buf[end] == '\r' && buf[end + 1u] == '\n')) end++;
        if (end - line > 15u) {
            bool match = true;
            for (size_t i = 0; i < 15u; i++) {
                if (lc((unsigned char)buf[line + i]) != k_cl[i]) { match = false; break; }
            }
            if (match) {
                const char *p = buf + line + 15u;
                const char *e = buf + end;
                while (p < e && (*p == ' ' || *p == '\t')) p++;
                int64_t v = 0;
                int digits = 0;
                while (p < e && *p >= '0' && *p <= '9' && v < 100000000) {
                    v = v * 10 + (*p - '0');
                    digits++;
                    p++;
                }
                if (!digits || p != e) return O2N_HTTP_MALFORMED;
                cl = v;
            }
        }
        line = end + 2u;
    }

    size_t have = len - he;
    size_t bn;
    if (cl >= 0) {
        if (have < (size_t)cl) return O2N_HTTP_NEED_MORE;
        bn = (size_t)cl;
    } else {
        bn = have;
    }

    int64_t v_now = 0, v_off = 0, v_ver = 0;
    if (json_int(buf + he, bn, "now", &v_now) != 0 ||
        json_int(buf + he, bn, "offset", &v_off) != 0 ||
        json_int(buf + he, bn, "version", &v_ver) != 0 ||
        v_ver < 0 || v_ver > (int64_t)UINT32_MAX) {
        return (cl < 0 && bn == 0u) ? O2N_HTTP_NEED_MORE : O2N_HTTP_FIELDS;
    }
    *now = v_now;
    *offset = v_off;
    *version = (uint32_t)v_ver;
    return O2N_HTTP_OK;
}
