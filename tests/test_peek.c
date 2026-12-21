// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/peek.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static bool load(void *ctx,uint64_t address,uint64_t *value)
{
    if (address>32) return false;
    *value=address+16;
    return true;
}
int main(int argc, char **argv)
{
    O2nPeek p;
    CHECK(o2n_peek_parse("main+0x004 x22+0x10>>-0x8:0x38",&p));
    CHECK(p.reg==22 && p.offset==4 && p.size==56 && p.nsteps==4 && o2n_peek_callee_saved(&p));
    /* Original normalizes the module offset and retains expression spelling. */
    CHECK(!strcmp(p.text,"main+0x4 x22+0x10>>-0x8:0x38"));
    uint64_t result;
    uint32_t failed;
    CHECK(o2n_peek_eval(&p,0,load,NULL,&result,&failed) && result==40);
    CHECK(!o2n_peek_eval(&p,16,load,NULL,&result,&failed) && failed==2);
    CHECK(o2n_peek_parse_value("main+0x4 sp+0x8",&p) && p.reg==31 && !o2n_peek_callee_saved(&p));
    CHECK(!strcmp(p.text,"sp+0x8"));
    CHECK(!o2n_peek_parse_value("main+0x2 x0",&p));
    CHECK(!o2n_peek_parse_value("main+0x4 x01",&p));
    CHECK(!o2n_peek_parse_value("main+0x4 x31",&p));
    CHECK(!o2n_peek_parse_value("main+0x4 x0>>>>>>>>>",&p));
    CHECK(!o2n_peek_parse("main+0x4 x1:0x9",&p));
    CHECK(!o2n_peek_parse("main+0x4 x1:0x100008",&p));
    O2nPeekCond c;
    CHECK(!o2n_peek_parse_cond("main+0x4 x1== 0x5",&c));
    CHECK(o2n_peek_parse_cond("main+0x4 x1> >= 0x20",&c) && c.mask==UINT64_MAX);
    bool yes;
    CHECK(!o2n_peek_cond_eval(&c,99,load,NULL,&yes));
    CHECK(o2n_peek_cond_eval(&c,16,load,NULL,&yes) && yes);
    const char *test[]={"==","!=",">=","<"};
    for (int i=0;i<4;++i) {
        char line[80];
        snprintf(line,sizeof line,"main+0x4 x0&0xf %s 0x4",test[i]);
        CHECK(o2n_peek_parse_cond(line,&c) && c.op==i && c.mask==15 && c.value==4);
        CHECK(o2n_peek_cond_eval(&c,20,load,NULL,&yes) && yes==(i%2==0));
    }
    if (failures) return 1;
    puts("PEEK_PASS");
}
