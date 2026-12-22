// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nvn_fmt.h>
#include <deko3d.h>

/* Numeric format identities follow the published NVN identifiers and
 * installed deko3d API. Component families share the same vertex layout.
 * Only image formats have integer-clear flags. */
#define V(n, image, width, type, flags) [n] = {image,width,type,flags}
#define U O2N_FMT_INT|O2N_FMT_UINT
#define I O2N_FMT_INT
#define N8(n,d,w) V(n,d,w,2,0), V(n+1,d+1,w,1,0), V(n+2,d+2,w,4,U), V(n+3,d+3,w,3,I)
#define N16(n,d,w) V(n,d,w,7,0), N8(n+1,d+1,w)
#define N32(n,d,w) V(n,d,w,7,0), V(n+1,d+1,w,4,U), V(n+2,d+2,w,3,I)
#define SCALE(n,w) V(n,0,w,5,0), V(n+1,0,w,6,0)
#define IMG(n,d) V(n,d,0,0,0)
static const O2nNvnFormat formats[0x9d] = {
    N8(1,1,29), N16(5,5,27), N32(10,10,18),
    N8(13,13,24), N16(17,17,15), N32(22,22,4),
    V(25,0,19,2,0), V(26,0,19,1,0), V(27,0,19,4,0), V(28,0,19,3,0),
    V(29,0,5,7,0), V(30,0,5,2,0), V(31,0,5,1,0), V(32,0,5,4,0), V(33,0,5,3,0),
    N32(34,25,2), N8(37,28,10), N16(41,32,3), N32(46,37,1),
    V(0x31,40,0,0,O2N_FMT_DEPTH),
    V(0x32,41,0,0,O2N_FMT_DEPTH),
    V(0x33,42,0,0,O2N_FMT_DEPTH),
    V(0x34,43,0,0,O2N_FMT_DEPTH),
    V(0x35,44,0,0,O2N_FMT_DEPTH),
    V(0x36,45,0,0,O2N_FMT_DEPTH),
    IMG(0x37,46),
    IMG(0x38,47),
    IMG(0x39,48),
    IMG(0x3a,49),
    IMG(0x3b,50),
    IMG(0x3c,51),
    V(0x3d,52,48,2,0),
    V(0x3e,53,48,4,U),
    V(0x3f,54,49,7,0),
    IMG(0x40,55),
    IMG(0x41,56),
    IMG(0x42,57),
    IMG(0x43,58),
    IMG(0x44,59),
    IMG(0x45,60),
    IMG(0x46,61),
    IMG(0x47,62),
    IMG(0x48,63),
    IMG(0x49,64),
    IMG(0x4a,65),
    IMG(0x4b,66),
    IMG(0x4c,67),
    IMG(0x4d,68),
    IMG(0x4e,69),
    IMG(0x4f,70),
    IMG(0x50,71),
    SCALE(0x51,29),
    SCALE(0x53,27),
    SCALE(0x55,18),
    SCALE(0x57,24),
    SCALE(0x59,15),
    SCALE(0x5b,4),
    SCALE(0x5d,19),
    SCALE(0x5f,5),
    SCALE(0x61,2),
    SCALE(0x63,10),
    SCALE(0x65,3),
    SCALE(0x67,1),
    V(0x69,0,48,1,0), V(0x6a,0,48,3,0), SCALE(0x6b,48),
    V(0x6d,72,0,0,0),
    V(0x6e,73,0,0,0),
    V(0x6f,74,0,0,U),
    V(0x70,75,0,0,I),
    V(0x71,76,0,0,0),
    V(0x72,77,0,0,0),
    V(0x73,78,0,0,0),
    V(0x74,79,0,0,U),
    V(0x75,80,0,0,I),
    V(0x76,81,0,0,0),
    V(0x77,82,0,0,U),
    V(0x78,83,0,0,I),
    V(0x79,84,0,0,0),
    V(0x7a,85,0,0,0),
    V(0x7b,86,0,0,0),
    V(0x7c,87,0,0,0),
    V(0x7d,88,0,0,0),
    V(0x7e,89,0,0,0),
    V(0x7f,90,0,0,0),
    V(0x80,91,0,0,0),
    V(0x81,92,0,0,0),
    V(0x82,93,0,0,0),
    V(0x83,94,0,0,0),
    V(0x84,95,0,0,0),
    V(0x85,96,0,0,0),
    V(0x86,97,0,0,0),
    V(0x87,98,0,0,0),
    V(0x88,99,0,0,0),
    V(0x89,100,0,0,0),
    V(0x8a,101,0,0,0),
    V(0x8b,102,0,0,0),
    V(0x8c,103,0,0,0),
    V(0x8d,104,0,0,0),
    V(0x8e,105,0,0,0),
    V(0x8f,106,0,0,0),
    V(0x90,107,0,0,0),
    V(0x91,108,0,0,0),
    V(0x92,109,0,0,0),
    V(0x93,110,0,0,0),
    V(0x94,111,0,0,0),
    V(0x95,112,0,0,0),
    V(0x96,113,0,0,0),
    V(0x97,114,0,0,0),
    V(0x98,115,0,0,0),
    V(0x99,116,0,0,0),
    V(0x9a,117,10,2,O2N_FMT_BGRA),
    V(0x9b,118,0,0,0),
    V(0x9c,119,0,0,0),
};
const O2nNvnFormat *o2n_nvn_format(uint32_t n)
{
    return n<sizeof formats/sizeof formats[0]?formats+n:NULL;
}

uint32_t o2n_dk_format_block(uint32_t dk,uint32_t *bw,uint32_t *bh)
{
    unsigned w=1,h=1,bytes=0;
    if(!dk || dk>=DkImageFormat_Count) return 0;
    if(dk>=84 && dk<=111) {
        static const uint8_t dims[][2]={{4,4},{5,4},{5,5},{6,5},{6,6},{8,5},{8,6},{8,8},{10,5},{10,6},{10,8},{10,10},{12,10},{12,12}};
        unsigned index=(dk-84)%14;
        w=dims[index][0];h=dims[index][1];bytes=16;
    } else if(dk>=56 && dk<=71) {
        w=h=4;
        bytes=(dk==56||dk==57||dk==60||dk==61||dk==64||dk==65)?8:16;
    } else if(dk>=120) {
        w=h=4;
        bytes=(dk==122||dk==123||dk==126||dk==129)?16:8;
    } else {
        /* End of each consecutive group of equal uncompressed sizes. */
        static const uint8_t groups[][2]={{4,1},{9,2},{12,4},{16,2},{21,4},{24,8},
            {27,12},{31,4},{36,8},{39,16},{40,1},{41,2},{44,4},{45,8},{47,4},
            {51,2},{55,4},{75,4},{80,8},{83,16},{115,2},{119,4}};
        for(unsigned i=0;i<sizeof groups/sizeof groups[0];++i)
            if(dk<=groups[i][0]) {bytes=groups[i][1];break;}
    }
    if(bw)*bw=w;
    if(bh)*bh=h;
    return bytes;
}

uint32_t o2n_nvn_dk_depth(uint32_t target,int32_t depth,bool *partial)
{
    unsigned d=depth>0?(unsigned)depth:1;
    if(partial)*partial=target==9 && d%6;
    return target==9?(d+5)/6:d;
}

bool o2n_nvn_vattrib_bad(uint32_t word)
{
    return !(word & (63u<<21)) || !(word & (7u<<27));
}
uint32_t o2n_nvn_vattrib_fix(uint32_t word)
{
    return o2n_nvn_vattrib_bad(word) ? 0x3a400040u | (word&31) : word;
}

bool o2n_nvn_tic_view_dims(uint32_t tic[8],uint32_t image_dk,uint32_t view_dk)
{
    unsigned iw,ih,vw,vh;
    unsigned original=o2n_dk_format_block(image_dk,&iw,&ih);
    unsigned view=o2n_dk_format_block(view_dk,&vw,&vh);
    unsigned layout=(tic[2]>>21)&7;
    if(!original || original!=view || (iw==vw && ih==vh) || (layout!=3 && layout!=4))return false;
    uint32_t width=(tic[4]&65535)+1,height=(tic[5]&65535)+1;
    width=((width+iw-1)/iw)*vw;
    height=((height+ih-1)/ih)*vh;
    if(width>65536)width=65536;
    if(height>65536)height=65536;
    tic[4]=(tic[4]&0xffff0000u)|((width-1)&65535);
    tic[5]=(tic[5]&0xffff0000u)|((height-1)&65535);
    return true;
}

static int32_t api_minor=O2N_NVN_API_MINOR_DEFAULT;
static uint32_t minimum=512;
void o2n_nvn_set_api_minor(int32_t minor) {api_minor=minor;}
void o2n_nvn_set_command_min(uint32_t bytes) {minimum=bytes;}
bool o2n_nvn_device_info(uint32_t item,int32_t *out)
{
    switch(item) {
    case 0: *out=O2N_NVN_API_MAJOR;break;
    case 1: *out=api_minor;break;
    case 0x15: *out=minimum;break;
    case 0x5a: *out=0;break;
    case 0x28: case 0x29: case 0x2a: *out=1;break;
    case 0x59: *out=2;break;
    case 0x7: case 0xb: case 0xc: case 0xd: case 0x13: case 0x35: case 0x3c: case 0x58: *out=4;break;
    case 0x46: *out=5;break;
    case 0x5: case 0x14: case 0x23: *out=8;break;
    case 0x2: *out=14;break;
    case 0x6: case 0x8: case 0xa: case 0x1b: case 0x26: case 0x2c: *out=16;break;
    case 0x9: case 0xe: case 0xf: case 0x10: case 0x36: case 0x38: case 0x4f: case 0x5f: *out=32;break;
    case 0x1e: case 0x7c: *out=64;break;
    case 0x39: *out=128;break;
    case 0x4: case 0x11: case 0x12: case 0x16: case 0x53: case 0x6f: *out=256;break;
    case 0x1c: case 0x1d: case 0x1f: *out=1024;break;
    case 0x4e: *out=2048;break;
    case 0x19: case 0x25: case 0x27: case 0x50: case 0x56: case 0x5b: case 0x5d: *out=4096;break;
    case 0x1a: case 0x54: case 0x5c: *out=16384;break;
    case 0x17: case 0x18: *out=18432;break;
    case 0x21: case 0x22: *out=65535;break;
    case 0x3: case 0x51: case 0x52: *out=65536;break;
    case 0x55: *out=262144;break;
    case 0x24: *out=1048576;break;
    default:return false;
    }
    return true;
}
