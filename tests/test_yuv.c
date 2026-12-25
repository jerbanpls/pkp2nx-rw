// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* Synthetic frame headers from RFC 6386 and the WebM VP9 bitstream
 * specification. Color matrices from BT.601/709. The original binary's
 * observable rounding is nearest at 13 fractional bits. */
#include <o2n/yuv.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static unsigned failures;
#define CHECK(x) do { if (!(x)) { if (failures < 20) fprintf(stderr,"%d: %s\n",__LINE__,#x); ++failures; } } while (0)

static void bits(uint8_t *p,unsigned *pos,unsigned value,unsigned n)
{
    for (; n; --n, ++*pos)
        p[*pos/8] |= ((value>>(n-1))&1u) << (7-*pos%8);
}

static void headers(void)
{
    uint8_t vp8[10]={0,0,0,0x9d,0x01,0x2a,0x80,0x82,0xe0,0x41};
    int w,h;
    CHECK(o2n_key_frame_size(false,vp8,sizeof vp8,&w,&h) && w==640 && h==480);
    for(size_t i=0;i<sizeof vp8;i++) CHECK(!o2n_key_frame_size(false,vp8,i,&w,&h));
    vp8[0]=1;
    CHECK(!o2n_key_frame_size(false,vp8,sizeof vp8,&w,&h));
    vp8[0]=0;vp8[3]=0;
    CHECK(!o2n_key_frame_size(false,vp8,sizeof vp8,&w,&h));
    vp8[3]=0x9d;vp8[6]=0;vp8[7]=0;
    CHECK(!o2n_key_frame_size(false,vp8,sizeof vp8,&w,&h));
    for(unsigned profile=0;profile<4;profile++)for(unsigned color=0;color<8;color++){
        if(color==7 && !(profile&1))continue;
        uint8_t vp9[16]={0}; unsigned n=0;
        bits(vp9,&n,2,2);
        bits(vp9,&n,profile&1,1);bits(vp9,&n,profile>>1,1);
        if(profile==3)bits(vp9,&n,0,1);
        bits(vp9,&n,2,4);
        bits(vp9,&n,0x498342,24);
        if(profile>=2)bits(vp9,&n,0,1);
        bits(vp9,&n,color,3);
        if(color!=7) {
            bits(vp9,&n,0,1);
            if(profile&1)bits(vp9,&n,0,3);
        }else bits(vp9,&n,0,1);
        bits(vp9,&n,1919,16);bits(vp9,&n,1079,16);
        unsigned length=(n+7)/8;
        CHECK(o2n_key_frame_size(true,vp9,length,&w,&h) && w==1920 && h==1080);
        for(unsigned i=0;i<length;i++)CHECK(!o2n_key_frame_size(true,vp9,i,&w,&h));
        vp9[0]^=0x80;
        CHECK(!o2n_key_frame_size(true,vp9,length,&w,&h));
    }
}
static uint8_t clip(int n){return n<0?0:n>255?255:(uint8_t)n;}
static void rgba(void)
{
    for(int matrix=0;matrix<2;matrix++)for(int full=0;full<2;full++){
        double kr=matrix?.2126:.299,kb=matrix?.0722:.114,kg=1-kr-kb;
        double yscale=full?1.:255./219,uvscale=full?1.:255./224;
        int cy=lround(8192*yscale),rv=lround(8192*uvscale*2*(1-kr)),
            gu=lround(-8192*uvscale*2*kb*(1-kb)/kg),
            gv=lround(-8192*uvscale*2*kr*(1-kr)/kg),
            bu=lround(8192*uvscale*2*(1-kb));
        for(int y=0;y<256;y+=7)for(int u=0;u<256;u+=11)for(int v=0;v<256;v+=13){
            uint8_t p[12]={y,y,y,y,y,y,y,y,u,v,u,v},d[16],ref[16];
            int l=(y-(full?0:16))*cy,cu=u-128,cv=v-128;
            uint8_t r=clip((l+rv*cv+4096)>>13),g=clip((l+gu*cu+gv*cv+4096)>>13),
                    b=clip((l+bu*cu+4096)>>13);
            for(int swap=0;swap<2;swap++){
                memset(d,0xee,sizeof d);memset(ref,0xee,sizeof ref);
                const O2nNv12 from={p,4,2};
                const O2nRgba fast={d,3,1,swap},plain={ref,3,1,swap};
                const O2nYuvColours colours={matrix,full};
                o2n_nv12_to_rgba(&from,&fast,colours);
                o2n_nv12_to_rgba_c(&from,&plain,colours);
                CHECK(!memcmp(d,ref,sizeof d));
                for(int k=0;k<3;k++)CHECK(d[4*k]==(swap?b:r)&&d[4*k+1]==g&&
                    d[4*k+2]==(swap?r:b)&&d[4*k+3]==255);
                CHECK(d[12]==0xee);
            }
        }
    }
}
static void layout(void)
{
    uint8_t y[8*6],u[4*3],v[5*3],d[8*6*3/2+1],ref[sizeof d];
    for(unsigned i=0;i<sizeof y;i++)y[i]=i;
    for(unsigned i=0;i<sizeof u;i++)u[i]=80+i;
    for(unsigned i=0;i<sizeof v;i++)v[i]=160+i;
    for(int pw=2;pw<=6;pw+=2)for(int ph=2;ph<=6;ph+=2){
        for(int w=2;w<=8;w+=2)for(int h=2;h<=6;h+=2){
            CHECK(o2n_nv12_bytes(w,h).all==(size_t)w*h*3/2);
            memset(d,0xee,sizeof d);memset(ref,0xee,sizeof ref);
            const O2nI420 from={y,u,v,8,4,5,pw,ph};
            o2n_i420_to_nv12(&from,d,w,h);
            o2n_i420_to_nv12_c(&from,ref,w,h);
            CHECK(!memcmp(d,ref,sizeof d));
            for(int j=0;j<h;j++)for(int i=0;i<w;i++)
                CHECK(d[j*w+i]==(i<pw&&j<ph?y[j*8+i]:16));
            for(int j=0;j<h/2;j++)for(int i=0;i<w/2;i++){
                CHECK(d[w*h+j*w+i*2]==(i<pw/2&&j<ph/2?u[j*4+i]:128));
                CHECK(d[w*h+j*w+i*2+1]==(i<pw/2&&j<ph/2?v[j*5+i]:128));
            }
            CHECK(d[o2n_nv12_bytes(w,h).all]==0xee);
        }
    }
}
/* The last column of an odd width has the colour of the pair before it. */
static void odd_width(void)
{
    uint8_t p[5*2+5],d[5*2*4];
    memset(p,120,10);
    for(int k=0;k<2;k++){p[10+2*k]=90;p[10+2*k+1]=200;}
    p[14]=7; /* no pair has this byte */
    const O2nNv12 from={p,5,2};
    const O2nRgba to={d,5,2,false};
    o2n_nv12_to_rgba(&from,&to,(O2nYuvColours){true,false});
    for(int k=1;k<10;k++)CHECK(!memcmp(d,d+4*k,4));
}
int main(void)
{
    headers();layout();rgba();odd_width();
    CHECK(o2n_yuv_selftest()==0);
    if(failures)return 1;
    puts("YUV_PASS");
}
