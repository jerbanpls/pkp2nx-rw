// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nvn_cmd.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"line %d: %s\n",__LINE__,#c); ++failures; } } while (0)
static _Alignas(16) uint8_t cmd[4096],ctl[4096],cmd2[4096],ctl2[4096];
static unsigned records;
static _Alignas(16) unsigned char spill_arena[8][O2N_NVN_SPILL_BLOCK];
static unsigned allocated, freed, callbacks[2];
static void *alloc_spill(void) { return allocated==8 ? NULL : spill_arena[allocated++]; }
static void free_spill(void *p) { (void)p; ++freed; }
static void memory_callback(void *p,int event,size_t min,void *data)
{
    (void)data;
    if(event!=0 && event!=1) { CHECK(0); return; }
    ++callbacks[event];
    if(event==0) { CHECK(min>=512); o2n_nvn_cmd_add(p,O2N_NVN_OUT_OF_COMMAND_MEMORY,cmd2,sizeof cmd2); }
    else { CHECK(min>=256); o2n_nvn_cmd_add(p,O2N_NVN_OUT_OF_CONTROL_MEMORY,ctl2,sizeof ctl2); }
}

static void check_record(void *ctx,uint32_t op,const void *payload,uint32_t size)
{
    CHECK(size==8 && op==10+records && *(const uint64_t *)payload==op);
    ++records;
}
static void setup(O2nNvnCmd *c,void *a,void *b)
{
    o2n_nvn_cmd_init(c,NULL);
    o2n_nvn_cmd_add(c,O2N_NVN_OUT_OF_COMMAND_MEMORY,a,4096);
    o2n_nvn_cmd_add(c,O2N_NVN_OUT_OF_CONTROL_MEMORY,b,4096);
    o2n_nvn_cmd_begin(c);
}
int main(int argc,char **argv)
{
    O2nNvnCmd c={0}, d={0};
    if (argc>1) {
        clock_t start=clock();
        uint64_t count=0;
        for (unsigned i=0;i<200000;++i) {
            setup(&c,cmd,ctl);
            for (unsigned j=0;j<128;++j) {
                uint64_t *p=o2n_nvn_cmd_put(&c,10,8);
                if(!p) return 2;
                *p=j;
            }
            count+=o2n_nvn_cmd_end(&c)!=0;
        }
        printf("%.2f M records/s count=%llu\n",25.6*CLOCKS_PER_SEC/(clock()-start),(unsigned long long)count);
        return count!=200000;
    }
    setup(&c,cmd,ctl);
    CHECK(o2n_nvn_cmd_command_free(&c)==4096);
    for(unsigned i=0;i<3;++i) {
        if(i==2) o2n_nvn_cmd_split(&c);
        uint64_t *p=o2n_nvn_cmd_put(&c,10+i,8);
        if(!p) return 2;
        *p=10+i;
    }
    CHECK(c.cmd_used==48 && o2n_nvn_cmd_command_free(&c)==4048);
    uint64_t handle=o2n_nvn_cmd_end(&c);
    CHECK(handle && o2n_nvn_cmd_pieces(handle,100)==2);
    O2nNvnWalk walk;
    records=0;
    walk=o2n_nvn_cmd_walk(handle,check_record,NULL);
    CHECK(walk.records==3 && walk.pieces==2 && !walk.bad && records==3);
    uint64_t flat[3];
    o2n_nvn_cmd_flatten(handle,flat,2);
    CHECK(!flat[2] && o2n_nvn_cmd_pieces((uintptr_t)flat,3)==2);
    setup(&d,cmd2,ctl2);
    CHECK(o2n_nvn_cmd_call(&d,handle));
    uint64_t called=o2n_nvn_cmd_end(&d);
    records=0;
    walk=o2n_nvn_cmd_walk(called,check_record,NULL);
    CHECK(records==3 && !walk.bad);
    setup(&d,cmd2,ctl2);
    CHECK(o2n_nvn_cmd_copy(&d,handle,12));
    uint64_t copied=o2n_nvn_cmd_end(&d);
    memset(cmd,0,sizeof cmd);
    records=0;
    walk=o2n_nvn_cmd_walk(copied,check_record,NULL);
    CHECK(records==3 && !walk.bad);
    CHECK(!o2n_nvn_cmd_put(&d,0,8));
    o2n_nvn_cmd_fini(&d);
    CHECK(d.magic==O2N_NVN_CMD_DONE);
    O2nNvnCmd e={0};
    o2n_nvn_cmd_init(&e,NULL);
    o2n_nvn_cmd_set_callback(&e,memory_callback);
    o2n_nvn_cmd_add(&e,O2N_NVN_OUT_OF_COMMAND_MEMORY,cmd,16);
    o2n_nvn_cmd_add(&e,O2N_NVN_OUT_OF_CONTROL_MEMORY,ctl,16);
    o2n_nvn_cmd_begin(&e);
    CHECK(o2n_nvn_cmd_put(&e,10,8));
    o2n_nvn_cmd_split(&e);
    CHECK(o2n_nvn_cmd_put(&e,11,8));
    handle=o2n_nvn_cmd_end(&e);
    CHECK(handle && callbacks[0]==1 && callbacks[1]==1);
    walk=o2n_nvn_cmd_walk(handle,NULL,NULL);
    CHECK(walk.links==1 && walk.records==2 && !walk.bad);
    o2n_nvn_cmd_fini(&e);
    g_o2n_nvn_rec.spill=true;
    g_o2n_nvn_rec.block_take=alloc_spill;
    g_o2n_nvn_rec.block_give=free_spill;
    o2n_nvn_cmd_init(&e,NULL);
    o2n_nvn_cmd_begin(&e);
    for(unsigned i=0;i<80;++i) CHECK(o2n_nvn_cmd_put(&e,1,24));
    handle=o2n_nvn_cmd_end(&e);
    CHECK(handle && allocated==4 && !e.cmd_used && !e.ctl_used);
    walk=o2n_nvn_cmd_walk(handle,NULL,NULL);
    CHECK(walk.records==80 && walk.pieces==3 && !walk.bad);
    o2n_nvn_cmd_fini(&e);
    CHECK(freed==allocated);
    /* a size at address 0 is no room: what is recorded is dropped */
    g_o2n_nvn_rec.spill=false;
    setup(&e,NULL,ctl);
    CHECK(!o2n_nvn_cmd_command_free(&e) && !o2n_nvn_cmd_put(&e,1,8) && e.drops==1);
    CHECK(o2n_nvn_cmd_end(&e));
    setup(&e,cmd,NULL);
    CHECK(!o2n_nvn_cmd_control_free(&e) && o2n_nvn_cmd_put(&e,1,8) && !e.drops);
    CHECK(!o2n_nvn_cmd_end(&e) && e.drops==1);
    if(failures)return 1;
    puts("NVN_CMD_PASS");
}
