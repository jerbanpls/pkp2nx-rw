// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nvn_abi.h>
#include <o2n/nvn_state.h>
#include <o2n/nvn_fmt.h>
#include <o2n/nvn_vmap.h>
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
int main(void)
{
    CHECK(!o2n_nvn_state_lookup("not-an-nvn-function"));
    CHECK(o2n_nvn_state_count==204);
    for(size_t i=0;i<o2n_nvn_state_count;++i)
        CHECK(o2n_nvn_state_lookup(o2n_nvn_state_entries[i].name)==o2n_nvn_state_entries[i].fn);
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
        CALL(VertexAttribStateSetFormat,Set2)(&attr,i,16);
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
    if(failures)return 1;
    puts("NVN_STATE_PASS");
}
