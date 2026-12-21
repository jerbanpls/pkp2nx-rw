// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/dither.h>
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
    float data[88];
    for (unsigned n=16;n<=64;n*=4) {
        for (unsigned mode=0;mode<3;++mode) {
            for (int i=0;i<88;++i) data[i]=-1;
            for (unsigned i=0;i<n;++i) {
                float j=(5*i)%n;
                data[4+i]=mode==0 ? j/n : mode==1 ? (j+0.5f)/n : (j+1)/(n+1);
            }
            uint32_t first=123;
            CHECK(o2n_dither_flatten((uint8_t *)data,sizeof data,&first)==1 && first==16);
            for (unsigned i=0;i<n;++i) CHECK(data[i+4]==O2N_DITHER_THRESHOLD);
            CHECK(data[3]==-1 && data[n+4]==-1);
        }
    }
    /* Original rejects ascending ramps and leaves first untouched on misses. */
    uint32_t first=77;
    for (int i=0;i<16;++i) data[i]=i/16.f;
    CHECK(!o2n_dither_flatten((uint8_t *)data,64,&first) && first==77);
    data[0]=data[1];
    CHECK(!o2n_dither_flatten((uint8_t *)data,64,&first));
    for (int i=0;i<32;++i) data[i]=(15-i%16)/16.f;
    CHECK(o2n_dither_flatten((uint8_t *)data,128,&first)==2 && first==0);
    if (failures) return 1;
    puts("DITHER_PASS");
}
