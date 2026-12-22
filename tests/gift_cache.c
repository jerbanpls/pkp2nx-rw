/* Mystery Gift store (src/common/gift.c): names, MD5, listing order, limits,
   path split and reads. Made-up file contents only: no game data. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "o2n/gift.h"

static int fails;
#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                    \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

static void hex(const uint8_t d[16], char out[33])
{
    for (int i = 0; i < 16; i++) {
        sprintf(out + 2 * i, "%02x", d[i]);
    }
}

static int md5_is(const char *text, size_t n, const char *want)
{
    uint8_t d[16];
    char h[33];
    o2n_gift_md5((const uint8_t *)text, n, d);
    hex(d, h);
    return strcmp(h, want) == 0;
}

int main(void)
{
    /* Names. */
    CHECK(o2n_gift_name_ok("normal"));
    CHECK(o2n_gift_name_ok("a.b-c_9"));
    CHECK(o2n_gift_name_ok("x"));
    CHECK(!o2n_gift_name_ok(""));
    CHECK(!o2n_gift_name_ok(NULL));
    CHECK(!o2n_gift_name_ok(".."));
    CHECK(!o2n_gift_name_ok("."));
    CHECK(o2n_gift_name_ok(".a"));
    CHECK(!o2n_gift_name_ok("a..b"));
    CHECK(!o2n_gift_name_ok("../x"));
    CHECK(!o2n_gift_name_ok("a/b"));
    CHECK(!o2n_gift_name_ok("a\\b"));
    CHECK(!o2n_gift_name_ok("a b"));
    char n31[32], n32[33];
    memset(n31, 'a', 31);
    n31[31] = 0;
    memset(n32, 'a', 32);
    n32[32] = 0;
    CHECK(o2n_gift_name_ok(n31));
    CHECK(!o2n_gift_name_ok(n32));
    char field[32];
    memset(field, 'a', 32); /* no NUL in the field */
    CHECK(!o2n_gift_field_ok(field));
    memset(field, 0, 32);
    strcpy(field, "normal");
    CHECK(o2n_gift_field_ok(field));

    /* MD5 (RFC 1321 test suite), including the 55/56/64-byte padding edges. */
    CHECK(md5_is("", 0, "d41d8cd98f00b204e9800998ecf8427e"));
    CHECK(md5_is("abc", 3, "900150983cd24fb0d6963f7d28e17f72"));
    CHECK(md5_is("message digest", 14, "f96b697d7cb7938d525a2f31aaf161d0"));
    const char *alnum = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    CHECK(md5_is(alnum, 62, "d174ab98d277d9f5a5611c2c9f419d9f"));
    const char *digits = "1234567890123456789012345678901234567890"
                         "1234567890123456789012345678901234567890";
    CHECK(md5_is(digits, 80, "57edf4a22be3c955ac49da2e2107b67a"));
    char a55[64], a56[64], a64[64];
    memset(a55, 'a', 55);
    memset(a56, 'a', 56);
    memset(a64, 'a', 64);
    CHECK(md5_is(a55, 55, "ef1772b6dff9a122358552954ad0df65"));
    CHECK(md5_is(a56, 56, "3b0c8ac703f828b04c6c197006d17218"));
    CHECK(md5_is(a64, 64, "014842d480b571495a4a0363793f7367"));

    /* The store: name order, duplicates, a 0-byte file, limits. */
    O2nGiftCache *c = calloc(1, sizeof(*c));
    static const uint8_t b1[56] = {1, 2, 3}, b2[3] = {9, 8, 7};
    CHECK(o2n_gift_add(c, "normal", "zeta", b1, sizeof(b1)) == 0);
    CHECK(o2n_gift_add(c, "normal", "Alpha", b2, sizeof(b2)) == 0);
    CHECK(o2n_gift_add(c, "normal", "empty", NULL, 0) == 0);
    CHECK(o2n_gift_add(c, "normal", "beta", b2, sizeof(b2)) == 0);
    CHECK(o2n_gift_add(c, "normal", "beta", b2, sizeof(b2)) == -1); /* duplicate */
    CHECK(o2n_gift_add(c, "normal", "../up", b2, sizeof(b2)) == -1);
    CHECK(o2n_gift_add(c, "a/b", "x", b2, sizeof(b2)) == -1);
    CHECK(o2n_gift_add(c, "normal", "big", b2, O2N_GIFT_MAX_FILE + 1) == -1);
    CHECK(c->dirs == 1 && c->files == 4 && c->bytes == 56 + 3 + 3);

    const O2nGiftDir *d = o2n_gift_dir(c, "normal");
    CHECK(d != NULL);
    CHECK(o2n_gift_dir(c, "other") == NULL);
    CHECK(o2n_gift_dir(c, "..") == NULL);
    O2nGiftEntry e[100];
    int n = o2n_gift_list(d, e, 100);
    CHECK(n == 4);
    /* Byte order: upper case before lower case. */
    CHECK(strcmp(e[0].name, "Alpha") == 0 && strcmp(e[1].name, "beta") == 0 &&
          strcmp(e[2].name, "empty") == 0 && strcmp(e[3].name, "zeta") == 0);
    CHECK(e[3].size == 56 && e[2].size == 0);
    uint8_t want[16];
    o2n_gift_md5(b1, sizeof(b1), want);
    CHECK(memcmp(e[3].digest, want, 16) == 0);
    CHECK(o2n_gift_list(d, e, 2) == 2 && strcmp(e[1].name, "beta") == 0);
    CHECK(o2n_gift_list(d, e, 0) == 0);

    /* Reads: whole, at an offset, past the end, an empty file. */
    const O2nGiftFile *f = o2n_gift_file(c, "normal", "zeta");
    CHECK(f != NULL);
    uint8_t buf[100];
    memset(buf, 0xee, sizeof(buf));
    CHECK(o2n_gift_read(f, 0, buf, sizeof(buf)) == 56 && memcmp(buf, b1, 56) == 0 && buf[56] == 0xee);
    CHECK(o2n_gift_read(f, 1, buf, 2) == 2 && buf[0] == 2 && buf[1] == 3);
    CHECK(o2n_gift_read(f, 56, buf, 10) == 0);
    CHECK(o2n_gift_read(f, 1000, buf, 10) == 0);
    CHECK(o2n_gift_read(f, -1, buf, 10) == 0);
    const O2nGiftFile *z = o2n_gift_file(c, "normal", "empty");
    CHECK(z != NULL && o2n_gift_read(z, 0, buf, 10) == 0);
    CHECK(o2n_gift_file(c, "normal", "nothere") == NULL);
    CHECK(o2n_gift_file(c, "nodir", "zeta") == NULL);

    /* 100 files per directory, then refused; 8 directories, then refused. */
    O2nGiftCache *m = calloc(1, sizeof(*m));
    char nm[16];
    for (int i = 0; i < 100; i++) {
        snprintf(nm, sizeof(nm), "f%03d", 99 - i);
        CHECK(o2n_gift_add(m, "normal", nm, b2, 1) == 0);
    }
    CHECK(o2n_gift_add(m, "normal", "f100", b2, 1) == -1);
    O2nGiftEntry all[100];
    CHECK(o2n_gift_list(o2n_gift_dir(m, "normal"), all, 100) == 100);
    int sorted = 1;
    for (int i = 1; i < 100; i++) {
        sorted &= strcmp(all[i - 1].name, all[i].name) < 0;
    }
    CHECK(sorted);
    for (int i = 1; i < O2N_GIFT_MAX_DIRS; i++) {
        snprintf(nm, sizeof(nm), "d%d", i);
        CHECK(o2n_gift_add(m, nm, "x", b2, 1) == 0);
    }
    CHECK(o2n_gift_add(m, "d9", "x", b2, 1) == -1);

    /* Total size limit. */
    O2nGiftCache *t = calloc(1, sizeof(*t));
    uint8_t *mb = calloc(1, O2N_GIFT_MAX_FILE);
    for (int i = 0; i < 4; i++) {
        snprintf(nm, sizeof(nm), "m%d", i);
        CHECK(o2n_gift_add(t, "normal", nm, mb, O2N_GIFT_MAX_FILE) == 0);
    }
    CHECK(o2n_gift_add(t, "normal", "m4", mb, 1) == -1);

    /* Open by path. */
    char dn[32], fn[32];
    CHECK(o2n_gift_split("normal/zeta", dn, fn) && strcmp(dn, "normal") == 0 && strcmp(fn, "zeta") == 0);
    CHECK(!o2n_gift_split("normal", dn, fn));
    CHECK(!o2n_gift_split("/zeta", dn, fn));
    CHECK(!o2n_gift_split("normal/", dn, fn));
    CHECK(!o2n_gift_split("a/b/c", dn, fn));
    CHECK(!o2n_gift_split("../zeta", dn, fn));
    CHECK(!o2n_gift_split("normal/..", dn, fn));
    CHECK(!o2n_gift_split(NULL, dn, fn));
    char longp[80];
    snprintf(longp, sizeof(longp), "%s/x", n32);
    CHECK(!o2n_gift_split(longp, dn, fn));
    snprintf(longp, sizeof(longp), "x/%s", n31);
    CHECK(o2n_gift_split(longp, dn, fn) && strcmp(fn, n31) == 0);

    free(c);
    free(m);
    free(t);
    free(mb);
    if (fails) {
        printf("GIFT_CACHE_FAIL (%d)\n", fails);
        return 1;
    }
    printf("GIFT_CACHE_PASS\n");
    return 0;
}
