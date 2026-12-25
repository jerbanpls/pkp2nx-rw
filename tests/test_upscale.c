// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/upscale.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
static unsigned failures;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;} } while(0)
int main(void)
{
    CHECK(!strcmp(o2n_up_name(0),"") && !strcmp(o2n_up_name(1),"sharp"));
    CHECK(!strcmp(o2n_up_label(2),"FSR 1") && !strcmp(o2n_up_label(99),"None"));
    CHECK(o2n_up_from_name("fsr1")==2 && o2n_up_from_name("xyz")==0);
    CHECK(!strcmp(o2n_up_passes(0,true),"FXAA + Bilinear"));
    CHECK(!strcmp(o2n_up_passes(1,false),"Bilinear + sharpening"));
    O2nUpUniforms u;
    O2nUpRect s={2,3,8,10},d={4,5,16,20};
    o2n_up_uniforms(&u,s,20,24,d,40,true,.5f);
    CHECK(u.frag[0]==-4 && u.frag[1]==-1 && u.frag[2]==35);
    CHECK(u.map[0]==.5f && u.map[1]==.5f && u.map[2]==2 && u.map[3]==3);
    CHECK(u.lim[0]==2.5f && u.lim[3]==12.5f && u.misc[2]==.5f && u.box[2]==9);
    d=o2n_up_window_rect(d,40,true);
    CHECK(d.x==4 && d.y==15 && d.w==16 && d.h==20);
    CHECK(o2n_up_half(1.00048828125f)==0x3c00 && o2n_up_half(1.00146484375f)==0x3c02);
    for(unsigned i=0;i<65536;i++) {
        float f=o2n_up_float(i);
        if(!isnan(f))CHECK(o2n_up_half(f)==i);
    }
    uint32_t a[1024];
    O2nUpCheck c;
    uint16_t h[1024],src[576];
    o2n_up_test_source(a);
    CHECK(a[0]==0xffff00ff && a[26]==0xff0000ff && a[30]==0xff00ff00 && a[74]==0xffff0000 && a[78]==0xffffffff);
    o2n_up_hdr_source(src);
    for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++){
        unsigned p=y*16+x;
        a[p]=(x>=12||y>=12)?O2N_UP_TEST_MARKER:(x<6?(y<6?0xff0000ff:0xffff0000):(y<6?0xff00ff00:0xffffffff));
        for(unsigned c=0;c<4;c++)h[4*p+c]=(x>=12||y>=12)?O2N_UP_HDR_MARKER:src[4*((y<6?3:8)*12+(x<6?3:8))+c];
    }
    c=o2n_up_test_check(a);CHECK(!c.wrong && !c.first);
    CHECK(!o2n_up_hdr_check(h).wrong);
    a[0]^=0x09000000;c=o2n_up_test_check(a);CHECK(c.wrong==1 && !c.first);
    a[0]^=0x09000000;
    a[102]=O2N_UP_TEST_MARKER;c=o2n_up_test_check(a);CHECK(c.wrong==1 && c.first==102);
    h[408]=O2N_UP_HDR_MARKER;c=o2n_up_hdr_check(h);CHECK(c.wrong==1 && c.first==102);
    h[408]=0;h[0]=0; CHECK(o2n_up_hdr_check(h).wrong==1);
    o2n_up_fxaa_source(a);CHECK(a[0]==0xffb3cce6 && a[255]==0xff33261a);
    c=o2n_up_fxaa_check(a);CHECK(!c.wrong && !c.blended);
    a[50]=(a[50]&~255u)|80; c=o2n_up_fxaa_check(a);CHECK(c.wrong==1 && c.first==50);
    o2n_up_fxaa_source(a); a[48]=(a[48]&~255u)|80; c=o2n_up_fxaa_check(a);CHECK(!c.wrong && c.blended==1);
    o2n_up_fxaa_hdr_source(h);c=o2n_up_fxaa_hdr_check(h);CHECK(!c.wrong && !c.blended);
    o2n_up_edge_picture(a,false);CHECK(a[0]==0xffff00ff && a[42]==0xffc814e6);
    o2n_up_edge_picture(a,true);CHECK(!o2n_up_edge_check(a).wrong&&!o2n_up_edge_check(a).worst);
    a[0]^=0xff;CHECK(o2n_up_edge_check(a).wrong==1&&o2n_up_edge_check(a).worst>16);
    if(failures)return 1;
    puts("UPSCALE_PASS");
}
