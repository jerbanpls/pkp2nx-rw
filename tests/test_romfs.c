// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/romfs.h>
#include <o2n/util.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static char err[200];
static O2nRomfsEntry entries[5000];
static char names[5000][240];

static void bench(void)
{
    for (int i = 0; i < 5000; ++i) {
        snprintf(names[i], sizeof names[i], "dir%02d/file%04d", i%50, i);
        entries[i] = (O2nRomfsEntry){names[i], 31, false};
    }
    O2nRomfsImage image;
    if (o2n_romfs_build(entries, 5000, &image, err, sizeof err)) exit(2);
    uint64_t sum = 0;
    unsigned x = 41;
    clock_t start = clock();
    for (unsigned i = 0; i < 4000000; ++i) {
        x = 1664525*x + 1013904223;
        O2nRomfsSpan s;
        if (!o2n_romfs_span(&image, 512 + x%159999, 100, &s)) exit(2);
        sum += s.len + (s.kind == O2N_ROMFS_SPAN_FILE ? s.file : 0);
    }
    printf("%.2f M/s sum=%llu\n", 4.0*CLOCKS_PER_SEC/(clock()-start), (unsigned long long)sum);
    o2n_romfs_free(&image);
}

/* Walk the serialized buckets independently of the builder. */
static uint32_t lookup(O2nRomfsImage *im, int dir, unsigned parent, const char *name)
{
    const uint8_t *h = im->header + (dir ? 8 : 40);
    const uint8_t *buckets = im->meta + (o2n_rd64(h) - im->meta_offset);
    const uint8_t *table = im->meta + (o2n_rd64(h+16) - im->meta_offset);
    size_t length = strlen(name);
    uint32_t hash = o2n_romfs_hash(parent, name, length);
    uint32_t pos = o2n_rd32(buckets + 4*(hash % (o2n_rd64(h+8)/4)));
    unsigned header = dir ? 24 : 32;
    for (unsigned i = 0; i <= im->file_count + im->dir_count; ++i) {
        if (pos == O2N_ROMFS_EMPTY) return pos;
        if ((uint64_t)pos + header > o2n_rd64(h+24)) break;
        const uint8_t *row = table + pos;
        if (o2n_rd32(row) == parent && o2n_rd32(row+header-4) == length &&
            !memcmp(row+header, name, length)) return pos;
        pos = o2n_rd32(row+header-8);
    }
    CHECK(0);
    return O2N_ROMFS_EMPTY;
}

static void tree(void)
{
    char temp[1024];
    snprintf(temp, sizeof temp, "%s/romfs-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : ".");
    if (!mkdtemp(temp) || chdir(temp)) exit(2);
    CHECK(!mkdir("empty",0700) && !mkdir("sub",0700) && !mkdir("sub/猫",0700));
    entries[0] = (O2nRomfsEntry){"empty",0,true};
    for (unsigned i = 1; i <= 300; ++i) {
        snprintf(names[i], sizeof names[i], "sub/猫/%0*u", i == 1 ? 220 : 4, 301-i);
        FILE *fp = fopen(names[i], "wb");
        if (!fp) exit(2);
        unsigned bytes = i%25;
        for (unsigned j = 0; j < bytes; ++j) fputc((i+j)&255,fp);
        fclose(fp);
        struct stat st;
        CHECK(!stat(names[i], &st));
        entries[i] = (O2nRomfsEntry){names[i],st.st_size,false};
    }
    O2nRomfsImage im;
    if (o2n_romfs_build(entries, 301, &im, err, sizeof err)) exit(2);
    CHECK(im.file_count == 300 && im.dir_count == 4);
    CHECK(o2n_rd64(im.header) == 80 && o2n_rd64(im.header+72) == 512);
    CHECK(im.meta_offset == o2n_rd64(im.header+8) && im.size == im.meta_offset+im.meta_size);
    CHECK(lookup(&im,1,0,"empty") != O2N_ROMFS_EMPTY);
    uint32_t parent = lookup(&im,1,lookup(&im,1,0,"sub"),"猫");
    CHECK(parent != O2N_ROMFS_EMPTY && lookup(&im,0,parent,"missing") == O2N_ROMFS_EMPTY);
    const uint8_t *table = im.meta + (o2n_rd64(im.header+56)-im.meta_offset);
    for (unsigned i = 0; i < im.file_count; ++i) {
        O2nRomfsFile f = im.files[i];
        const char *path = entries[f.entry].path;
        uint32_t pos = lookup(&im,0,parent,strrchr(path,'/')+1);
        CHECK(pos != O2N_ROMFS_EMPTY && !(f.offset%16));
        if (pos != O2N_ROMFS_EMPTY) {
            CHECK(o2n_rd64(table+pos+8)+512 == f.offset);
            CHECK(o2n_rd64(table+pos+16) == f.size);
        }
        if (i) CHECK(strcmp(entries[im.files[i-1].entry].path,path) < 0);
    }
    /* Serve one request spanning the header, padding, all files and metadata. */
    O2nRomfsSpan s;
    uint64_t bytes = 0, expected = 0;
    for (int i = 1; i <= 300; ++i) expected += entries[i].size;
    for (uint64_t off = 0; off < im.size; off += s.len) {
        if (!o2n_romfs_span(&im,off,im.size-off,&s) || !s.len || s.len > im.size-off) exit(2);
        if (off < 80) CHECK(s.kind == O2N_ROMFS_SPAN_MEM && s.mem == im.header+off);
        else if (off >= im.meta_offset)
            CHECK(s.kind == O2N_ROMFS_SPAN_MEM && s.mem == im.meta+(off-im.meta_offset));
        else if (s.kind == O2N_ROMFS_SPAN_FILE) {
            O2nRomfsFile f = im.files[s.file];
            CHECK(f.offset+s.file_off == off && s.len == f.size-s.file_off);
            FILE *fp = fopen(entries[f.entry].path,"rb");
            if (!fp) exit(2);
            for (unsigned j = 0; j < s.len; ++j) CHECK(fgetc(fp) == ((f.entry+j)&255));
            fclose(fp);
            bytes += s.len;
        } else CHECK(s.kind == O2N_ROMFS_SPAN_ZERO);
    }
    CHECK(bytes == expected && !o2n_romfs_span(&im,im.size,1,&s));
    CHECK(o2n_romfs_span(&im,im.files[1].offset+1,1,&s) && s.len == 1 && s.file_off == 1);
    o2n_romfs_free(&im);
    CHECK(!o2n_romfs_build(NULL,0,&im,err,sizeof err) && im.dir_count == 1);
    o2n_romfs_free(&im);
    O2nRomfsEntry bad[] = {{"d",1,false},{"d/a",2,false}};
    CHECK(o2n_romfs_build(bad,2,&im,err,sizeof err) == -1 && *err);
    bad[1] = bad[0];
    CHECK(o2n_romfs_build(bad,2,&im,err,sizeof err) == -1);
    bad[0].path = "a//b";
    CHECK(o2n_romfs_build(bad,1,&im,err,sizeof err) == -1);
}

static void parts(void)
{
    /* Original bucket rounding changes at 19, excludes divisors through 17. */
    CHECK(o2n_romfs_buckets(0)==3 && o2n_romfs_buckets(14)==15);
    CHECK(o2n_romfs_buckets(20)==23 && o2n_romfs_buckets(360)==361);
    CHECK(o2n_romfs_hash(23,"猫",3)==0xc3c40e18);
    CHECK(o2n_romfs_parts_base("a.o2n-parts")==1 && !o2n_romfs_parts_base(".o2n-parts"));
    CHECK(!o2n_romfs_parts_base("abc"));
    CHECK(o2n_romfs_part_index("0")==0 && o2n_romfs_part_index("63")==63);
    CHECK(o2n_romfs_part_index("01")==-1 && o2n_romfs_part_index("64")==-1);
    uint64_t sizes[] = {3,5}, at, left;
    uint32_t part;
    CHECK(o2n_romfs_part_at(sizes,2,3,&part,&at,&left) && part==1 && !at && left==5);
    CHECK(!o2n_romfs_part_at(sizes,2,8,&part,&at,&left));
    uint8_t data[80] = O2N_ROMFS_PACK_MAGIC;
    data[8]=2; data[12]=1; data[16]=data[24]=data[40]=4;
    data[50]=1; data[52]='a'; data[72]=1; data[74]=1; data[76]='b';
    O2nRomfsPackIndex ix;
    O2nRomfsPackItem item;
    CHECK(!o2n_romfs_pack_open(data,77,&ix,err,sizeof err));
    CHECK(o2n_romfs_pack_next(data,77,&ix,&item,err,sizeof err)==1 &&
          item.size==4 && !item.dir && item.path_len==1 && item.path[0]=='a');
    CHECK(o2n_romfs_pack_next(data,77,&ix,&item,err,sizeof err)==1 && item.dir);
    CHECK(!o2n_romfs_pack_next(data,77,&ix,&item,err,sizeof err));
    CHECK(o2n_romfs_pack_next(data,78,&ix,&item,err,sizeof err)==-1);
    CHECK(!o2n_romfs_pack_open(data,77,&ix,err,sizeof err));
    data[40]=5;
    CHECK(o2n_romfs_pack_next(data,77,&ix,&item,err,sizeof err)==-1);
    data[24]=3;
    CHECK(o2n_romfs_pack_open(data,77,&ix,err,sizeof err)==-1);
    data[0]=0;
    CHECK(o2n_romfs_pack_open(data,77,&ix,err,sizeof err)==-1);
}

static void overlay(void)
{
    CHECK(o2n_fnv64(O2N_FNV64_INIT,"hello",5)==0xa430d84680aabd0bull);
    uint8_t d[16+2*O2N_ROVL_ENTRY] = O2N_ROVL_MAGIC;
    d[8]=2;
    o2n_wr32(d+12,O2N_ROVL_ENTRY);
    for (int i=0; i<2; ++i) {
        uint8_t *r = d+16+i*O2N_ROVL_ENTRY;
        r[0]='a'; r[256]=30; r[264]=10*i; r[272]=5;
        o2n_wr64(r+280,sizeof d+5*i);
    }
    O2nRovlEntry out[2];
    CHECK(o2n_rovl_parse(d,sizeof d,sizeof d+10,out,2,err,sizeof err)==2);
    CHECK(out[1].offset==10 && out[1].length==5 && !strcmp(out[1].path,"a"));
    CHECK(o2n_rovl_parse(d,sizeof d,sizeof d+9,out,2,err,sizeof err)==-1);
    d[16+O2N_ROVL_ENTRY+264]=4;
    CHECK(o2n_rovl_parse(d,sizeof d,sizeof d+10,out,2,err,sizeof err)==-1);
    O2nRovl ranges[]={{5,3,5,100},{5,10,3,200}};
    uint64_t pack;
    uint32_t index;
    CHECK(o2n_rovl_piece(ranges,2,5,1,20,&pack,&index)==2 && pack==UINT64_MAX);
    CHECK(o2n_rovl_piece(ranges,2,5,11,8,&pack,&index)==2 && pack==201 && index==1);
    CHECK(o2n_rovl_piece(ranges,2,6,1,20,&pack,&index)==20 && pack==UINT64_MAX);
}

int main(int argc, char **argv)
{
    if (argc==2 && !strcmp(argv[1],"bench")) { bench(); return 0; }
    tree();
    parts();
    overlay();
    if (failures) return 1;
    puts("ROMFS_PASS");
}
