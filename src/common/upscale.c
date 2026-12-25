// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/upscale.h>
#include <string.h>
#include <math.h>

const float o2n_up_strength[O2N_UP_COUNT]={0.0f,1.0f,0.87055056f};

/* A mode as the profile names it, and as the pages do, alone and behind FXAA. */
static const struct {
    const char *name, *label, *with_fxaa;
} modes[O2N_UP_COUNT]={
    [O2N_UP_NONE]={"","None","FXAA + Bilinear"},
    [O2N_UP_SHARP]={"sharp","Bilinear + sharpening","FXAA + Bilinear + sharpening"},
    [O2N_UP_FSR1]={"fsr1","FSR 1","FXAA + FSR 1"},
};
static uint32_t known(uint32_t mode){return mode<O2N_UP_COUNT?mode:O2N_UP_NONE;}
const char *o2n_up_name(uint32_t mode){return modes[known(mode)].name;}
const char *o2n_up_label(uint32_t mode){return modes[known(mode)].label;}
const char *o2n_up_passes(uint32_t mode,bool fxaa)
{
    mode=known(mode);
    return fxaa?modes[mode].with_fxaa:modes[mode].label;
}
/* The search ends at none, which any other name is. */
uint32_t o2n_up_from_name(const char *name)
{
    uint32_t mode=name?O2N_UP_COUNT-1:O2N_UP_NONE;
    while(mode!=O2N_UP_NONE && strcmp(name,modes[mode].name))--mode;
    return mode;
}
void o2n_up_uniforms(O2nUpUniforms *u,O2nUpRect s,uint32_t tw,uint32_t th,
                     O2nUpRect d,uint32_t target_h,bool flip,float strength)
{
    *u=(O2nUpUniforms){
        .frag={-(float)d.x,flip?-1:1,flip?(float)target_h-d.y:-(float)d.y,0},
        .map={(float)s.w/d.w,(float)s.h/d.h,s.x,s.y},
        .lim={s.x+.5f,s.y+.5f,s.x+s.w-.5f,s.y+s.h-.5f},
        .misc={1.f/tw,1.f/th,strength,0},
        .box={s.x,s.y,s.x+s.w-1,s.y+s.h-1}
    };
}
O2nUpRect o2n_up_window_rect(O2nUpRect d,uint32_t h,bool flip)
{
    if(flip)d.y=(uint64_t)d.y+d.h<=h?h-d.y-d.h:0;
    return d;
}

/* Binary16 conversion based on the IEEE 754 exponent and significand
 * widths. The discarded bits round to nearest with ties to even. */
static uint32_t rounded_shift(uint32_t value,unsigned n)
{
    uint32_t half=1u<<(n-1),low=value&((1u<<n)-1),hi=value>>n;
    return hi+(low>half || (low==half && (hi&1)));
}
uint16_t o2n_up_half(float f)
{
    uint32_t bits;
    memcpy(&bits,&f,4);
    unsigned sign=(bits>>16)&0x8000u,exp=(bits>>23)&255u,mant=bits&0x7fffffu;
    if(exp==255)return sign|0x7c00u|(mant?0x200u:0);
    if(exp>=143)return sign|0x7c00u;
    if(exp<102)return sign;
    if(exp<113)return sign|rounded_shift(mant|0x800000u,126-exp);
    return sign+((exp-112)<<10)+rounded_shift(mant,13);
}
float o2n_up_float(uint16_t h)
{
    uint32_t bits=((uint32_t)h&0x8000u)<<16;
    unsigned e=(h>>10)&31,m=h&1023;
    if(e==31)bits|=0x7f800000u|(m<<13);
    else if(e)bits|=(e+112)<<23 | m<<13;
    else if(m){
        unsigned exponent=113;
        while(!(m&1024)){m<<=1;--exponent;}
        bits|=exponent<<23 | (m&1023)<<13;
    }
    float f;
    memcpy(&f,&bits,4);
    return f;
}

static const uint32_t quadrants[]={0xff0000ff,0xff00ff00,0xffff0000,0xffffffff,0xffff00ff};
static const float hdr[5][4]={{4,.25f,0,1},{0,2,.5f,.5f},{.5f,0,6,.25f},{1.5f,1.5f,1.5f,.75f},{8,0,8,1}};
static unsigned source_region(unsigned x,unsigned y)
{
    if(x<2 || y<2 || x>=10 || y>=10)return 4;
    return (x>=6)+2*(y>=6);
}
void o2n_up_test_source(uint32_t *a)
{
    for(unsigned y=0;y<12;y++)for(unsigned x=0;x<12;x++)a[y*12+x]=quadrants[source_region(x,y)];
}
void o2n_up_hdr_source(uint16_t *a)
{
    for(unsigned y=0;y<12;y++)for(unsigned x=0;x<12;x++)
        for(unsigned c=0;c<4;c++)a[4*(y*12+x)+c]=o2n_up_half(hdr[source_region(x,y)][c]);
}
static unsigned target_region(unsigned x,unsigned y)
{
    if(x>=12 || y>=12)return 4;
    if((x>=4 && x<8)||(y>=4&&y<8))return 5;
    return (x>=8)+2*(y>=8);
}
static unsigned channel(uint32_t p,unsigned c){return (p>>(8*c))&255;}
static unsigned diff(unsigned a,unsigned b){return a>b?a-b:b-a;}
static bool close_pixel(uint32_t a,uint32_t b)
{
    for(unsigned c=0;c<4;c++)if(diff(channel(a,c),channel(b,c))>O2N_UP_TEST_TOL)return false;
    return true;
}
static void error_at(uint32_t *bad,uint32_t *first,unsigned p)
{
    if(!(*bad)++ && first)*first=p;
}
uint32_t o2n_up_test_check(const uint32_t *a,uint32_t *first)
{
    uint32_t bad=0;
    if(first)*first=0;
    for(unsigned p=0;p<256;p++){
        unsigned region=target_region(p%16,p/16);
        if(region==5){if(a[p]==O2N_UP_TEST_MARKER)error_at(&bad,first,p);continue;}
        if(region==4?a[p]!=O2N_UP_TEST_MARKER:!close_pixel(a[p],quadrants[region]))error_at(&bad,first,p);
    }
    return bad;
}
static float fabs_value(float x){return x<0?-x:x;}
static float maxf(float a,float b){return a>b?a:b;}
static float minf(float a,float b){return a<b?a:b;}
static float clampf(float a,float lo,float hi){return minf(maxf(a,lo),hi);}
uint32_t o2n_up_hdr_check(const uint16_t *a,uint32_t *first)
{
    uint32_t bad=0;if(first)*first=0;
    for(unsigned p=0;p<256;p++){
        unsigned region=target_region(p%16,p/16);
        bool ok=true;
        for(unsigned c=0;c<4;c++){
            float v=o2n_up_float(a[4*p+c]);
            if(region==4)ok &= a[4*p+c]==O2N_UP_HDR_MARKER;
            else if(region==5)ok &= a[4*p+c]!=O2N_UP_HDR_MARKER;
            else ok &= fabs_value(v-hdr[region][c]) <= .01f+hdr[region][c]*.03f;
        }
        if(!ok)error_at(&bad,first,p);
    }
    return bad;
}
static bool light(int x,int y){return y<4+(x+2)/3;}
void o2n_up_fxaa_source(uint32_t *a)
{
    for(int p=0;p<256;p++)a[p]=light(p%16,p/16)?0xffb3cce6u:0xff33261au;
}
static const float fxaa_hdr[2][4]={{.05f,.1f,.2f,1},{6,4,2,.5f}};
void o2n_up_fxaa_hdr_source(uint16_t *a)
{
    for(int p=0;p<256;p++)for(unsigned c=0;c<4;c++)a[4*p+c]=o2n_up_half(fxaa_hdr[light(p%16,p/16)][c]);
}
static int clip(int a,int low,int high){return a<low?low:a>high?high:a;}
static bool flat(int x,int y,int radius)
{
    bool v=light(x,y);
    for(int dy=-radius;dy<=radius;dy++)for(int dx=-radius;dx<=radius;dx++)
        if(light(clip(x+dx,0,15),clip(y+dy,0,15))!=v)return false;
    return true;
}
uint32_t o2n_up_fxaa_check(const uint32_t *a,uint32_t *blended,uint32_t *first)
{
    uint32_t bad=0,mixed=0;if(first)*first=0;
    for(int p=0;p<256;p++){
        bool ok=true,v=light(p%16,p/16),same=flat(p%16,p/16,1);
        const float levels[2][4]={{.1f,.15f,.2f,1},{.9f,.8f,.7f,1}};
        for(unsigned c=0;c<4;c++){
            float lo=levels[same?v:0][c]*255.f;
            float hi=levels[same?v:1][c]*255.f;
            unsigned n=channel(a[p],c);
            if(n<lo-1.5f || n>hi+1.5f)ok=false;
        }
        if(a[p]==O2N_UP_TEST_MARKER)ok=false;
        if(ok && channel(a[p],0)>33 && channel(a[p],0)<222)++mixed;
        if(!ok)error_at(&bad,first,p);
    }
    if(blended)*blended=mixed;
    return bad;
}
uint32_t o2n_up_fxaa_hdr_check(const uint16_t *a,uint32_t *blended,uint32_t *first)
{
    uint32_t bad=0,mixed=0;if(first)*first=0;
    for(int p=0;p<256;p++){
        bool v=light(p%16,p/16),same=flat(p%16,p/16,1),ok=true;
        for(unsigned c=0;c<4;c++){
            float val=o2n_up_float(a[4*p+c]),lo,hi;
            if(same)lo=hi=fxaa_hdr[v][c];
            else {lo=minf(fxaa_hdr[0][c],fxaa_hdr[1][c]);hi=maxf(fxaa_hdr[0][c],fxaa_hdr[1][c]);}
            if(!(val>=lo-(.002f+lo*.01f)&&val<=hi+(.002f+hi*.01f)))ok=false;
        }
        float r=o2n_up_float(a[4*p]);
        if(ok&&r>.09f&&r<5.76f)++mixed;
        if(!ok)error_at(&bad,first,p);
    }
    if(blended)*blended=mixed;
    return bad;
}

/* Synthetic stripes and off-centre disc exercise edge directions. The
 * EASU kernel below is independently evaluated from the public FidelityFX
 * FSR 1 mathematical description (AMD MIT notice: src/runtime/shaders/LICENSE-FSR1.txt). */
static void edge_source(uint32_t *a)
{
    for(int y=0;y<20;y++)for(int x=0;x<20;x++){
        int i=x-2,j=y-2;
        unsigned r=255,g=0,b=255;
        if(i>=0&&i<16&&j>=0&&j<16){
            r=(2*i+3*j)%11<5?230:30;
            b=(3*i+11*j+1)%13<6?200:40;
            int dx=i-5,dy=j-10;g=dx*dx+dy*dy<=18?220:20;
        }
        a[y*20+x]=0xff000000u|(b<<16)|(g<<8)|r;
    }
}
static uint32_t sample(const uint32_t *a,int x,int y){return a[(clip(y,0,15)+2)*20+clip(x,0,15)+2];}
static float lum(const uint32_t *a,int x,int y)
{
    uint32_t p=sample(a,x,y);
    return (channel(p,0)*.5f+channel(p,1)+channel(p,2)*.5f)/255.f;
}
static float direction(float left,float middle,float right,float *length)
{
    float d=right-left;
    float ratio=minf(1,fabs_value(d)/maxf(maxf(fabs_value(right-middle),fabs_value(middle-left)),1.f/65536));
    *length=ratio*ratio;
    return d;
}
static float root(float x)
{
    /* Bounded positive input: Newton iteration for sqrt without libm. */
    float y=maxf(x,1.f);
    for(int i=0;i<12;i++)y=.5f*(y+x/y);
    return y;
}
static uint32_t interpolate(const uint32_t *a,int output_x,int output_y)
{
    int ix=(output_x-1)/2,iy=(output_y-1)/2;
    if(output_x==0)ix=-1;
    if(output_y==0)iy=-1;
    float px=(output_x*.5f-.25f)-ix,py=(output_y*.5f-.25f)-iy;
    float dx=0,dy=0,len=0;
    for(int j=0;j<2;j++)for(int i=0;i<2;i++){
        int x=ix+i,y=iy+j;
        float k=(i?px:1-px)*(j?py:1-py),m=lum(a,x,y),lx,ly;
        dx+=k*direction(lum(a,x-1,y),m,lum(a,x+1,y),&lx);
        dy+=k*direction(lum(a,x,y-1),m,lum(a,x,y+1),&ly);
        len+=k*(lx+ly);
    }
    float mag=dx*dx+dy*dy;
    if(mag<1.f/32768){dx=1;dy=0;}else {float inv=1/root(mag);dx*=inv;dy*=inv;}
    len=len*len*.25f;
    float stretch=1/maxf(fabs_value(dx),fabs_value(dy));
    float along=1+(stretch-1)*len,across=1-.5f*len,lobe=.5f-.29f*len;
    float sum=0,rgb[3]={0},lo[3]={255,255,255},hi[3]={0};
    for(int j=-1;j<=2;j++)for(int i=-1;i<=2;i++){
        if((i==-1||i==2)&&(j==-1||j==2))continue;
        float x=i-px,y=j-py;
        float u=(dx*x+dy*y)*along,v=(-dy*x+dx*y)*across;
        float d=minf(u*u+v*v,1/lobe);
        float w=((.25f*d-1.25f)*d+1)*(lobe*d-1)*(lobe*d-1);
        uint32_t p=sample(a,ix+i,iy+j);sum+=w;
        for(unsigned c=0;c<3;c++){
            float value=channel(p,c);
            rgb[c]+=w*value;
            if(i>=0&&i<=1&&j>=0&&j<=1){lo[c]=minf(lo[c],value);hi[c]=maxf(hi[c],value);}
        }
    }
    uint32_t result=0xff000000;
    for(unsigned c=0;c<3;c++)result|=(uint32_t)(clampf(rgb[c]/sum,lo[c],hi[c])+.5f)<<(8*c);
    return result;
}
void o2n_up_edge_picture(uint32_t *a,bool scaled)
{
    if(!scaled){edge_source(a);return;}
    uint32_t source[O2N_UP_EDGE_SRC*O2N_UP_EDGE_SRC];edge_source(source);
    for(int y=0;y<32;y++)for(int x=0;x<32;x++)a[y*32+x]=interpolate(source,x,y);
}
O2nUpEdge o2n_up_edge_check(const uint32_t *a)
{
    uint32_t reference[O2N_UP_EDGE_DST*O2N_UP_EDGE_DST];o2n_up_edge_picture(reference,true);
    O2nUpEdge found={0};
    for(unsigned p=0;p<1024;p++)for(unsigned c=0;c<3;c++){
        unsigned d=diff(channel(a[p],c),channel(reference[p],c));
        if(d>O2N_UP_EDGE_TOL)++found.wrong;
        if(d>found.worst)found.worst=d;
    }
    return found;
}
