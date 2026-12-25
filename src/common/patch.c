// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/patch.h>
#include <o2n/util.h>
#include <o2n/log.h>
#include <string.h>

static bool decimal(char c)
{
    return c >= '0' && c <= '9';
}

bool o2n_patch_is_nro(const char *module)
{
    if (o2n_strncmp(module,"nro",3) || !module[3]) return false;
    for (size_t i=3; module[i]; ++i)
        if (!decimal(module[i])) return false;
    return true;
}

int o2n_patch_split_nro(O2nPatch *patches, uint32_t *count, O2nPatch *out, uint32_t cap)
{
    uint32_t needed = 0;
    for (uint32_t i=0; i<*count; ++i)
        if (o2n_patch_is_nro(patches[i].module)) ++needed;
    if (needed > cap) return -1;
    uint32_t keep = 0, move = 0;
    for (uint32_t i=0; i<*count; ++i) {
        if (o2n_patch_is_nro(patches[i].module)) out[move++] = patches[i];
        else patches[keep++] = patches[i];
    }
    *count = keep;
    return (int)move;
}

/* "0x" and up to eight digits, up to a blank or the end, and the blanks behind. */
static bool number(const char **cursor, uint32_t *word)
{
    const char *s = *cursor;
    if (s[0]!='0' || (s[1]!='x' && s[1]!='X')) return false;
    const char *const digits = s += 2;
    uint32_t value = 0;
    for (; o2n_hex_digit(*s) < 16; ++s) {
        if (s-digits == 8) return false;
        value = value<<4 | o2n_hex_digit(*s);
    }
    if (s == digits || (*s && *s!=' ' && *s!='\t')) return false;
    *cursor = o2n_skip_blanks(s);
    *word = value;
    return true;
}

static bool location(const char **cursor, char *module, uint32_t *offset)
{
    const char *s = *cursor;
    unsigned n = 0;
    while (*s!='+') {
        unsigned lower = (unsigned char)*s | 32;
        if ((!decimal(*s) && (lower<'a' || lower>'z')) || n+1>=O2N_PATCH_MODULE_MAX)
            return false;
        module[n++] = *s++;
    }
    module[n] = 0;
    *cursor = s+1;
    return n && number(cursor,offset) && !(*offset%4);
}

static bool replacement(const char **cursor, O2nPatch *patch)
{
    if (**cursor!='b') return number(cursor,&patch->new_word);
    const char *p = *cursor+1;
    patch->branch = O2N_PATCH_B;
    if (*p=='l') {
        patch->branch = O2N_PATCH_BL;
        ++p;
    }
    if (*p!=':') return false;
    *cursor = p+1;
    return location(cursor,patch->target,&patch->target_offset);
}

/* The place and the word that is there now, which every kind of line starts with. */
static const char *site(const char *line, O2nPatch *patch)
{
    const char *p = o2n_skip_blanks(line);
    *patch = (O2nPatch){0};
    return location(&p,patch->module,&patch->offset) && number(&p,&patch->old_word) ? p : NULL;
}

/* The rest of a good line is its note; only then the caller gets the patch. */
static void accept(O2nPatch *out, O2nPatch *patch, const char *note)
{
    o2n_strlcpy(patch->note,note,sizeof patch->note);
    *out = *patch;
}

bool o2n_patch_parse(const char *value, O2nPatch *out)
{
    O2nPatch patch;
    const char *rest = site(value,&patch);
    if (!rest || !replacement(&rest,&patch)) return false;
    accept(out,&patch,rest);
    return true;
}

bool o2n_patch_parse_entry(const char *value, O2nPatch *out)
{
    O2nPatch patch;
    const char *const note = site(value,&patch);
    if (note) accept(out,&patch,note);
    return note != NULL;
}

/* Lets *bytes reach behind the word at a place, if that is in the cave. */
static void reach(uint32_t *bytes, const char *module, uint32_t offset)
{
    if (strcmp(module,O2N_PATCH_CAVE)) return;
    const uint32_t end = offset > UINT32_MAX-4 ? UINT32_MAX : offset+4;
    if (*bytes < end) *bytes = end;
}

/* The same for all that a list writes in the cave or jumps to there. */
static void reach_all(uint32_t *bytes, const O2nPatch *patches, uint32_t count)
{
    for (const O2nPatch *p=patches; p!=patches+count; ++p) {
        reach(bytes,p->module,p->offset);
        if (p->branch) reach(bytes,p->target,p->target_offset);
    }
}

static bool code_has(const O2nCode *code, uint32_t off)
{
    const uint32_t word = off/4;
    return off%4 == 0 && word < O2N_CODE_WORDS && (code->set[word/8]>>(word%8) & 1);
}

static void put_word(O2nCode *code, const O2nPatch *p)
{
    const uint32_t word = p->offset/4;
    code->word[word] = p->new_word; /* a branch's is worked out when the cave is placed */
    code->set[word/8] |= (uint8_t)(1u<<word%8);
    if (p->branch) code->branch[code->branch_count++] = *p;
    ++code->count;
    if (code->bytes < p->offset+4) code->bytes = p->offset+4;
}

/* Reads the words of a line, from the first one's place on: how many, or 0 if one is bad. */
static unsigned read_words(const char *p, const O2nCode *code, uint32_t offset,
                           O2nPatch items[O2N_CODE_LINE_WORDS])
{
    unsigned n = 0, branches = code->branch_count;
    for (; *p; ++n, offset+=4) {
        if (n == O2N_CODE_LINE_WORDS || offset >= O2N_PATCH_CAVE_MAX || code_has(code,offset))
            return 0;
        items[n] = (O2nPatch){.module=O2N_PATCH_CAVE,.offset=offset};
        if (!replacement(&p,&items[n])) return 0;
        if (items[n].branch && ++branches > O2N_CODE_BRANCH_MAX) return 0;
    }
    return n;
}

bool o2n_code_parse(const char *value, O2nCode *code)
{
    const char *p = o2n_skip_blanks(value);
    O2nPatch start, items[O2N_CODE_LINE_WORDS];
    if (!location(&p,start.module,&start.offset) || strcmp(start.module,O2N_PATCH_CAVE)) return false;
    /* All of the line is read before any of it is stored. */
    const unsigned n = read_words(p,code,start.offset,items);
    for (unsigned i=0; i<n; ++i) put_word(code,items+i);
    return n != 0;
}

const O2nPatch *o2n_code_clash(const O2nCode *code, const O2nPatch *patches, uint32_t count)
{
    for (const O2nPatch *p=patches; p!=patches+count; ++p)
        if (!strcmp(p->module,O2N_PATCH_CAVE) && code_has(code,p->offset)) return p;
    return NULL;
}

uint32_t o2n_patch_branch(uint64_t site, uint64_t target, bool link)
{
    /* The instruction has 26 bits for the way in words, with a sign. */
    const uint64_t half = UINT64_C(1)<<27, way = target-site;
    const bool aligned = site%4 == 0 && target%4 == 0;
    if (!aligned || way+half >= 2*half) return 0;
    return (link ? 0x94000000u : 0x14000000u) | ((uint32_t)(way>>2) & 0x03ffffffu);
}

static int error_at(char *err, size_t cap, const O2nPatch *p, const char *why)
{
    return o2n_refuse(err,cap,"%s+0x%x: %s",p->module,p->offset,why);
}

int o2n_patch_branches(O2nPatch *p, uint32_t count, O2nPatchTextFn text, void *ctx,
                       char *err, size_t errsz)
{
    for (; count; ++p,--count) {
        if (!p->branch) continue;
        uint32_t from_size=0, to_size=0;
        uint64_t from = text(ctx,p->module,&from_size);
        uint64_t to = text(ctx,p->target,&to_size);
        if (!from || !to || (uint64_t)p->offset+4 > from_size ||
            (uint64_t)p->target_offset+4 > to_size ||
            (!o2n_patch_is_nro(p->module) && o2n_patch_is_nro(p->target)))
            return error_at(err,errsz,p,"branch outside available text");
        const uint32_t word =
            o2n_patch_branch(from+p->offset,to+p->target_offset,p->branch==O2N_PATCH_BL);
        if (!word) return error_at(err,errsz,p,"branch out of reach or unaligned");
        p->new_word = word;
    }
    return 0;
}

/* What stands against a patch of this image, or NULL. */
static const char *objection(const O2nPatchImage *image, const O2nPatch *p)
{
    const size_t at = p->offset;
    const bool in_text = image->text_size >= 4 && at <= image->text_size-4;
    const bool in_ro = image->ro_size >= 4 && at >= image->ro_off &&
                       at-image->ro_off <= image->ro_size-4;
    if (at%4 || !(in_text || in_ro)) return "outside patchable regions";
    return o2n_rd32(image->bytes+at) == p->old_word ? NULL : "original word differs";
}

int o2n_patch_apply(const O2nPatchImage *image, const O2nPatch *patches, uint32_t count,
                    bool *applied, char *err, size_t errsz)
{
    /* All are checked before the first write: a wrong version of the game stays as it is. */
    const O2nPatch *const end = patches+count;
    for (const O2nPatch *p=patches; p!=end; ++p) {
        const char *const why = strcmp(p->module,image->name) ? NULL : objection(image,p);
        if (why) return error_at(err,errsz,p,why);
    }
    int written = 0;
    for (const O2nPatch *p=patches; p!=end; ++p) {
        if (strcmp(p->module,image->name)) continue;
        o2n_wr32(image->bytes+p->offset,p->new_word);
        O2N_INFO("patch %s+0x%x %s",image->name,p->offset,p->note);
        if (applied) applied[p-patches] = true;
        ++written;
    }
    return written;
}

uint32_t o2n_cave_need(const O2nCode *code, const O2nPatch *patches, uint32_t count)
{
    uint32_t bytes = code->bytes;
    reach_all(&bytes,code->branch,code->branch_count);
    reach_all(&bytes,patches,count);
    return bytes;
}

/* The words of the code lines, their branches worked out for where the cave is. */
static int place_code(const O2nCode *code, uint32_t *cave, uint32_t cave_bytes,
                      O2nPatchTextFn text, void *ctx, char *err, size_t errsz)
{
    const uint32_t room = cave_bytes < O2N_PATCH_CAVE_MAX ? cave_bytes : O2N_PATCH_CAVE_MAX;
    if (code->bytes > room || code->branch_count > O2N_CODE_BRANCH_MAX)
        return o2n_refuse(err,errsz,"code exceeds cave");
    /* Before anything is written, all branches have to reach. */
    uint32_t jump[O2N_CODE_BRANCH_MAX];
    for (uint32_t i=0; i<code->branch_count; ++i) {
        O2nPatch branch = code->branch[i];
        if (o2n_patch_branches(&branch,1,text,ctx,err,errsz)) return -1;
        jump[i] = branch.new_word;
    }
    for (uint32_t at=0; at<code->bytes; at+=4)
        if (code_has(code,at)) cave[at/4] = code->word[at/4];
    for (uint32_t i=0; i<code->branch_count; ++i) cave[code->branch[i].offset/4] = jump[i];
    return 0;
}

int o2n_cave_write(const O2nCode *code, uint32_t *cave, uint32_t cave_bytes,
                   const O2nPatch *patches, uint32_t count, bool *applied,
                   O2nPatchTextFn text, void *ctx, char *err, size_t errsz)
{
    if (place_code(code,cave,cave_bytes,text,ctx,err,errsz) < 0) return -1;
    const O2nPatchImage image = {
        .name=O2N_PATCH_CAVE, .bytes=(uint8_t *)cave, .text_size=cave_bytes};
    return o2n_patch_apply(&image,patches,count,applied,err,errsz);
}
