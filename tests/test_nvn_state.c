// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nvn_abi.h>
#include <o2n/nvn_state.h>
#include <o2n/nvn_fmt.h>
#include <o2n/nvn_vmap.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
#define CALL(n,type) ((type)o2n_nvn_state_lookup("nvn" #n))
typedef void (*Default)(void *);
typedef void (*Set)(void *,int);
typedef void (*Set2)(void *,int,int);
typedef void (*Set4)(void *,int,int,int,int);
typedef void (*Set5)(void *,int,int,int,int,int);
typedef int (*Get)(const void *);
typedef void (*SetFormat)(void *,int,int64_t);
/* NVNboolean is one byte: the caller leaves the rest of the register as it was. */
#define DIRTY(b) ((int)(0x7f3a5600u|(b)))
static void booleans(void)
{
    static const char *const names[]={"nvnDepthStencilStateSetDepthTestEnable","nvnDepthStencilStateSetDepthWriteEnable",
        "nvnDepthStencilStateSetStencilTestEnable","nvnMultisampleStateSetMultisampleEnable",
        "nvnMultisampleStateSetAlphaToCoverageEnable","nvnMultisampleStateSetAlphaToCoverageDither",
        "nvnMultisampleStateSetCoverageToColorEnable","nvnMultisampleStateSetSampleLocationsEnable",
        "nvnMultisampleStateSetSampleLocationsGridEnable","nvnMultisampleStateSetCoverageTruncationEnable",
        "nvnBlendStateSetAdvancedPremultipliedSrc","nvnBlendStateSetAdvancedNormalizedDst"};
    for(size_t i=0;i<sizeof names/sizeof *names;++i)for(unsigned on=0;on<2;++on){
        uint32_t clean[4]={0},dirty[4]={0};
        Set set=(Set)o2n_nvn_state_lookup(names[i]);
        set(clean,1);set(dirty,1);
        set(clean,on);set(dirty,DIRTY(on));
        if(memcmp(clean,dirty,sizeof clean)){fprintf(stderr,"%s\n",names[i]);++failures;}
    }
    NvnColorState color={{0}};
    CALL(ColorStateSetBlendEnable,Set2)(&color,2,DIRTY(0));CHECK(!color.words[0]);
    CALL(ColorStateSetBlendEnable,Set2)(&color,2,DIRTY(1));CHECK(color.words[0]==4);
    NvnChannelMaskState mask={0};
    CALL(ChannelMaskStateSetChannelMask,Set5)(&mask,1,DIRTY(1),DIRTY(0),DIRTY(0),DIRTY(1));
    CHECK(mask.masks==0x90);
}
static void getters(void)
{
    NvnBlendState blend={0};int a=0,b=0,c=0,d=0;
    CALL(BlendStateSetBlendFunc,Set4)(&blend,0x61,0x62,0x63,0x64);
    typedef void (*Get4)(const void *,int *,int *,int *,int *);
    CALL(BlendStateGetBlendFunc,Get4)(&blend,&a,&b,&c,&d);
    CHECK(a==0x61 && b==0x62 && c==0x63 && d==0x64);
    CALL(BlendStateGetBlendFunc,Get4)(&blend,NULL,NULL,NULL,NULL);
    NvnVertexAttribState attr;CALL(VertexAttribStateSetDefaults,Default)(&attr);
    CALL(VertexAttribStateSetFormat,SetFormat)(&attr,0x25,24);
    ptrdiff_t offset=-1; /* all 64 bits have to be written */
    typedef void (*GetFormat)(const void *,int *,ptrdiff_t *);
    CALL(VertexAttribStateGetFormat,GetFormat)(&attr,&a,&offset);
    CHECK(offset==24);
    NvnWin window={.crop={1,2,3,4}};int rect[5]={9,9,9,9,9};
    CALL(WindowGetCrop,void (*)(const void *,int *))(&window,rect);
    CHECK(rect[0]==1 && rect[1]==2 && rect[2]==3 && rect[3]==4 && rect[4]==9);
    NvnView view={0};
    CHECK(!CALL(TextureViewGetSwizzle,bool (*)(const void *,int *,int *,int *,int *))(&view,&a,&b,&c,&d));
    CHECK(a==2 && b==3 && c==4 && d==5);
    NvnTexBuilder tex={0};
    CALL(TextureBuilderSetSwizzle,Set4)(&tex,2,3,4,5);CHECK(!tex.has_swizzle);
    CALL(TextureBuilderSetSwizzle,Set4)(&tex,4,3,2,5);CHECK(tex.has_swizzle);
    NvnQueueBuilder queue={0};
    CALL(QueueBuilderSetQueueMemory,void (*)(void *,void *,size_t))(&queue,NULL,(size_t)5<<32);
    CHECK(CALL(QueueBuilderGetMemorySize,size_t (*)(const void *))(&queue)==UINT32_MAX);
}
int main(void)
{
    CHECK(!o2n_nvn_state_lookup("not-an-nvn-function"));
    CHECK(o2n_nvn_state_calls.count==204);
    for(size_t i=0;i<o2n_nvn_state_calls.count;++i)
        CHECK(o2n_nvn_state_lookup(o2n_nvn_state_calls.entry[i].name)==o2n_nvn_state_calls.entry[i].fn);
    NvnBlendState blend;
    CALL(BlendStateSetDefaults,Default)(&blend);
    CHECK(blend.target==0xc0000 && blend.state==0x1088c29);
    CALL(BlendStateSetBlendTarget,Set)(&blend,4);
    CALL(BlendStateSetBlendEquation,Set2)(&blend,2,3);
    CALL(BlendStateSetBlendFunc,Set4)(&blend,1,2,3,4);
    CHECK((blend.target&7)==4 && blend.state==(2u|(1u<<3)|(2u<<9)|(3u<<15)|(3u<<18)|(4u<<24)));
    NvnColorState color;
    CALL(ColorStateSetDefaults,Default)(&color);
    CALL(ColorStateSetBlendEnable,Set2)(&color,5,1);
    CHECK(color.words[0]==0x80320);
    CALL(ColorStateSetBlendEnable,Set2)(&color,5,0);
    CHECK(color.words[0]==0x80300);
    NvnChannelMaskState mask;
    CALL(ChannelMaskStateSetDefaults,Default)(&mask);
    CALL(ChannelMaskStateSetChannelMask,Set5)(&mask,3,0,1,0,1);
    CHECK(mask.masks==0xffffafff);
    NvnDepthStencilState ds;
    CALL(DepthStencilStateSetDefaults,Default)(&ds);
    CHECK((ds.words[0]&0xf7)==0x22 && ds.words[1]==0x81318131);
    CALL(DepthStencilStateSetDepthFunc,Set)(&ds,3);
    CALL(DepthStencilStateSetDepthTestEnable,Set)(&ds,1);
    CALL(DepthStencilStateSetDepthWriteEnable,Set)(&ds,0);
    CALL(DepthStencilStateSetStencilTestEnable,Set)(&ds,1);
    CHECK((ds.words[0]&0xf7)==0x35);
    CALL(DepthStencilStateSetStencilFunc,Set2)(&ds,3,2);
    CALL(DepthStencilStateSetStencilOp,Set4)(&ds,1,2,3,4);
    CHECK(ds.words[1]==0x21312342);
    NvnMultisampleState ms;
    CALL(MultisampleStateSetDefaults,Default)(&ms);
    CHECK(ms.enable && ms.a2c_dither);
    CALL(MultisampleStateSetMultisampleEnable,Set)(&ms,0);
    CALL(MultisampleStateSetAlphaToCoverageEnable,Set)(&ms,1);
    CHECK(!ms.enable && ms.alpha_to_coverage);
    NvnPolygonState poly;
    CALL(PolygonStateSetDefaults,Default)(&poly);
    CALL(PolygonStateSetCullFace,Set)(&poly,2);
    CALL(PolygonStateSetPolygonMode,Set)(&poly,1);
    CALL(PolygonStateSetPolygonOffsetEnables,Set)(&poly,3);
    CHECK(poly.words[0]==0x1800e);
    NvnVertexStreamState stream;
    CALL(VertexStreamStateSetDefaults,Default)(&stream);
    CALL(VertexStreamStateSetDivisor,Set)(&stream,3);
    CALL(VertexStreamStateSetStride,Set)(&stream,32);
    CHECK(stream.stride==32 && stream.divisor==3);
    for(int i=0;i<157;++i){
        NvnVertexAttribState attr;
        CALL(VertexAttribStateSetDefaults,Default)(&attr);
        CALL(VertexAttribStateSetStreamIndex,Set)(&attr,5);
        CALL(VertexAttribStateSetFormat,SetFormat)(&attr,i,16);
        const O2nNvnFormat *f=o2n_nvn_format(i);
        uint32_t expected=5|(16<<7);
        if(!f || !f->vsize || !f->vtype)expected|=0x3a400040;
        else expected|=(uint32_t)f->vsize<<21 | (uint32_t)f->vtype<<27 | ((f->flags&O2N_FMT_BGRA)?0x80000000u:0);
        CHECK(attr.words[0]==expected);
    }
    NvnSamplerBuilder sampler={.dev=(void*)0x123};
    CALL(SamplerBuilderSetDefaults,Default)(&sampler);
    CHECK(sampler.dev==(void*)0x123 && sampler.p.min_filter==1 && sampler.p.wrap_s==1 && sampler.p.lod_max==1000.f && sampler.p.aniso==1.f);
    NvnTexBuilder tex={.target=1,.format=0x25};
    CHECK(CALL(TextureBuilderGetStorageClass,Get)(&tex)==(int)o2n_nvn_storage_class(tex.format,tex.flags,tex.target));
    booleans();getters();
    if(failures)return 1;
    puts("NVN_STATE_PASS");
}
