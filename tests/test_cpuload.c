// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/cpuload.h>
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
    O2nCpuTable table={0};
    O2nTopItem top[4]={0};
    uint32_t have=0;
    if (argc>1) {
        clock_t start=clock();
        uint64_t sum=0;
        for (unsigned p=1; p<=100000; ++p) {
            have=0;
            o2n_cpu_begin(&table);
            for (unsigned tid=1; tid<=80; ++tid) {
                uint64_t delta=o2n_cpu_delta(&table,tid,p*tid);
                o2n_top_add(top,4,&have,(O2nTopItem){tid,delta,o2n_fw_kind(tid)});
                sum+=delta;
            }
        }
        printf("%.2f M/s sum=%llu\n",8.0*CLOCKS_PER_SEC/(clock()-start),(unsigned long long)sum);
        return 0;
    }
    /* Black-box mapping, labels, ties and saturated table behavior. */
    unsigned svc[]={0x1c,0x1a,0x18,0x34,0xb,0x21,0};
    const char *labels[]={"condition variables","locks","sync objects","address waits",
                          "sleeps and yields","IPC","other"};
    for (unsigned i=0;i<O2N_FW_KINDS;++i) {
        CHECK(o2n_fw_kind(svc[i])==i);
        CHECK(!strcmp(o2n_fw_kind_name(i),labels[i]));
    }
    CHECK(o2n_fw_kind(0x22)==O2N_FW_IPC && o2n_fw_kind(0x23)==O2N_FW_IPC);
    CHECK(!strcmp(o2n_fw_kind_name(99),"?"));
    o2n_cpu_begin(&table);
    for (unsigned i=1;i<=256;++i) CHECK(o2n_cpu_delta(&table,i,9)==9);
    CHECK(!o2n_cpu_delta(&table,300,1) && table.full==1);
    o2n_cpu_begin(&table);
    CHECK(o2n_cpu_delta(&table,3,19)==10 && !o2n_cpu_delta(&table,4,2));
    o2n_cpu_begin(&table);
    CHECK(o2n_cpu_delta(&table,300,12)==12 && o2n_cpu_delta(&table,3,25)==6);
    for (int i=0;i<8;++i) o2n_top_add(top,4,&have,(O2nTopItem){i,i/2,i+10});
    CHECK(have==4 && top[0].id==6 && top[1].id==7 && top[2].value==2 && top[3].extra==15);
    if (failures) return 1;
    puts("CPULOAD_PASS");
}
