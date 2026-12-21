// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/dksh_edit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)


int main(int argc, char **argv)
{
    /* Synthetic DKSH. Original accepts type 1, program header kind 2
       in the low five bits, one nibble per target in word 18. */
    for (unsigned trial=0;trial<10;++trial) {
        uint32_t ctl[64]={0x48534b44,24,256,256,24,1,1,16};
        uint32_t code[64]={0};
        ctl[17]=0x087f6080;
        ctl[18]=0x11;
        code[4]=2;
        code[22]=trial==0 ? 0x111 : 0xff;
        code[23]=3;
        switch (trial) {
        case 2: ctl[0]=0; break;
        case 3: ctl[5]=2; break;
        case 4: ctl[6]=3; break;
        case 5: ctl[7]=200; break;
        case 6: ctl[17]=123; break;
        case 7: ctl[18]=0; break;
        case 8: code[4]=1; break;
        case 9: code[23]=1; break;
        }
        uint32_t a[64],b[64];
        memcpy(a,ctl,256);
        memcpy(b,code,256);
        CHECK(o2n_dksh_drop_depth((uint8_t*)a,256,(uint8_t*)b,256)==(trial<2));
        if (trial<2) {
            ctl[18]=0;
            if (!trial) ctl[17]=0x20806080;
            code[23]=1;
        }
        CHECK(!memcmp(a,ctl,256) && !memcmp(b,code,256));
    }
    if (failures) return 1;
    puts("DKSH_EDIT_PASS");
}
