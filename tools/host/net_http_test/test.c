/* Host test of the island time reply parser (src/runtime/net_http_parse.c). */
#include <stdio.h>
#include <string.h>

#include "o2n/net_http.h"

static int failed, passed;

#define CHECK(c) do { if (c) passed++; else { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int parse(const char *s, int *st, int64_t *n, int64_t *o, uint32_t *v)
{
    *st = 0;
    return o2n_http_parse_reply(s, strlen(s), st, n, o, v);
}

int main(void)
{
    int st; int64_t n = 0, o = 0; uint32_t v = 0;
    const char *ok2 = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\ncontent-length: 44\r\n\r\n"
                      "{\"now\":1781000000,\"offset\":3600,\"version\":7}";
    CHECK(parse(ok2, &st, &n, &o, &v) == O2N_HTTP_OK);
    CHECK(st == 200 && n == 1781000000 && o == 3600 && v == 7);

    /* No Content-Length (body to the end) and spaces after colons. */
    CHECK(parse("HTTP/1.0 200 OK\r\n\r\n{\"now\": 5, \"offset\": 0, \"version\": 1}", &st, &n, &o, &v) == O2N_HTTP_OK);
    CHECK(n == 5 && o == 0 && v == 1);

    /* Negative offset, fields in another order. */
    CHECK(parse("HTTP/1.1 200 OK\r\nContent-Length: 47\r\n\r\n{\"version\":12,\"offset\":-86400,\"now\":1700000000}", &st, &n, &o, &v) == O2N_HTTP_OK);
    CHECK(o == -86400 && n == 1700000000 && v == 12);

    /* 404 */
    CHECK(parse("HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nnot found", &st, &n, &o, &v) == O2N_HTTP_STATUS);
    CHECK(st == 404);

    /* Truncated body (Content-Length says more than arrived). */
    CHECK(parse("HTTP/1.1 200 OK\r\nContent-Length: 41\r\n\r\n{\"now\":1781000000,\"offset\":36", &st, &n, &o, &v) == O2N_HTTP_NEED_MORE);
    /* Truncated headers, and truncated status line. */
    CHECK(parse("HTTP/1.1 200 OK\r\nContent-Len", &st, &n, &o, &v) == O2N_HTTP_NEED_MORE);
    CHECK(parse("HTT", &st, &n, &o, &v) == O2N_HTTP_NEED_MORE);
    CHECK(parse("", &st, &n, &o, &v) == O2N_HTTP_NEED_MORE);

    /* Missing fields. */
    CHECK(parse("HTTP/1.1 200 OK\r\nContent-Length: 23\r\n\r\n{\"now\":1,\"version\":2}   ", &st, &n, &o, &v) == O2N_HTTP_FIELDS);
    CHECK(parse("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}", &st, &n, &o, &v) == O2N_HTTP_FIELDS);
    /* Not a number / out of range / negative version. */
    CHECK(parse("HTTP/1.1 200 OK\r\nContent-Length: 40\r\n\r\n{\"now\":\"x\",\"offset\":1,\"version\":1}      ", &st, &n, &o, &v) == O2N_HTTP_FIELDS);
    CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"now\":99999999999999999999,\"offset\":1,\"version\":1}", &st, &n, &o, &v) == O2N_HTTP_FIELDS);
    CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"now\":1,\"offset\":1,\"version\":-1}", &st, &n, &o, &v) == O2N_HTTP_FIELDS);
    CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"now\":1,\"offset\":1,\"version\":4294967296}", &st, &n, &o, &v) == O2N_HTTP_FIELDS);
    /* A field beyond Content-Length is ignored. */
    CHECK(parse("HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n{\"now\":1,\"offset\":1,\"version\":1}", &st, &n, &o, &v) == O2N_HTTP_FIELDS);

    /* Malformed. */
    CHECK(parse("GARBAGE GARBAGE GARBAGE\r\n\r\n", &st, &n, &o, &v) == O2N_HTTP_MALFORMED);
    CHECK(parse("HTTP/1.1 20x OK\r\n\r\n", &st, &n, &o, &v) == O2N_HTTP_MALFORMED);
    CHECK(parse("HTTP/1.1 200 OK\r\nContent-Length: abc\r\n\r\n{}", &st, &n, &o, &v) == O2N_HTTP_MALFORMED);

    printf("net_http_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
