// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/patch.h>
#include <o2n/util.h>
#include <o2n/log.h>
#include <string.h>

static const char *spaces(const char *p)
{
    while (*p==' ' || *p=='\t') ++p;
    return p;
}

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

static bool number(const char **cursor, uint32_t *word)
{
    const char *s = *cursor;
    if (s[0]!='0' || (s[1]!='x' && s[1]!='X')) return false;
    s += 2;
    unsigned digits = 0;
    uint32_t value = 0;
    while (*s && *s!=' ' && *s!='\t') {
        unsigned lower = (unsigned char)*s | 32;
        if (++digits > 8) return false;
        if (decimal(*s)) value = value*16 + (*s-'0');
        else if (lower >= 'a' && lower <= 'f') value = value*16 + lower-'a'+10;
        else return false;
        ++s;
    }
    *cursor = spaces(s);
    *word = value;
    return digits != 0;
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

static bool parse(const char *line, O2nPatch *out, bool entry)
{
    const char *p = spaces(line);
    O2nPatch item = {0};
    if (!location(&p,item.module,&item.offset) || !number(&p,&item.old_word) ||
        (!entry && !replacement(&p,&item))) return false;
    o2n_strlcpy(item.note,p,sizeof item.note);
    *out = item;
    return true;
}

bool o2n_patch_parse(const char *value, O2nPatch *out)
{
    return parse(value,out,false);
}

bool o2n_patch_parse_entry(const char *value, O2nPatch *out)
{
    return parse(value,out,true);
}

static uint32_t extent(uint32_t end, const char *name, uint32_t offset)
{
    if (strcmp(name,O2N_PATCH_CAVE)) return end;
    if (offset > UINT32_MAX-4) return UINT32_MAX;
    return offset+4 > end ? offset+4 : end;
}

uint32_t o2n_patch_cave_bytes(const O2nPatch *p, uint32_t count)
{
    uint32_t end = 0;
    for (; count; --count,++p) {
        end = extent(end,p->module,p->offset);
        if (p->branch) end = extent(end,p->target,p->target_offset);
    }
    return end;
}

bool o2n_code_has(const O2nCode *code, uint32_t off)
{
    return off < O2N_PATCH_CAVE_MAX && !(off%4) && (code->set[off/32] & (1u<<((off/4)%8)));
}

bool o2n_code_parse(const char *value, O2nCode *code)
{
    const char *p = spaces(value);
    char module[O2N_PATCH_MODULE_MAX];
    uint32_t offset;
    if (!location(&p,module,&offset) || strcmp(module,O2N_PATCH_CAVE) || !*p) return false;
    /* Stage the whole line before updating any occupancy bits. */
    O2nPatch items[O2N_CODE_LINE_WORDS];
    unsigned n = 0, branches = code->branch_count;
    while (*p) {
        if (n == O2N_CODE_LINE_WORDS || offset >= O2N_PATCH_CAVE_MAX ||
            o2n_code_has(code,offset)) return false;
        O2nPatch *item = items+n++;
        *item = (O2nPatch){.module=O2N_PATCH_CAVE,.offset=offset};
        if (!replacement(&p,item)) return false;
        if (item->branch && ++branches > O2N_CODE_BRANCH_MAX) return false;
        offset += 4;
    }
    for (unsigned i=0; i<n; ++i) {
        uint32_t at = items[i].offset/4;
        code->word[at] = items[i].new_word;
        code->set[at/8] |= 1u<<(at%8);
        if (items[i].branch) code->branch[code->branch_count++] = items[i];
    }
    code->count += n;
    if (offset > code->bytes) code->bytes = offset;
    return true;
}

int o2n_code_clash(const O2nCode *code, const O2nPatch *p, uint32_t count)
{
    for (uint32_t i=0; i<count; ++i)
        if (!strcmp(p[i].module,O2N_PATCH_CAVE) && o2n_code_has(code,p[i].offset)) return (int)i;
    return -1;
}

bool o2n_patch_branch(uint64_t site, uint64_t target, bool link, uint32_t *word)
{
    if ((site|target)%4) return false;
    uint64_t reach = UINT64_C(1)<<27;
    if (target >= site ? target-site >= reach : site-target > reach) return false;
    uint32_t displacement = (uint32_t)((target-site)>>2) & 0x03ffffffu;
    *word = displacement | (link ? 0x94000000u : 0x14000000u);
    return true;
}

static int error_at(char *err, size_t cap, const O2nPatch *p, const char *why)
{
    if (err && cap) o2n_snprintf(err,cap,"%s+0x%x: %s",p->module,p->offset,why);
    return -1;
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
        if (!o2n_patch_branch(from+p->offset,to+p->target_offset,p->branch==O2N_PATCH_BL,
                              &p->new_word))
            return error_at(err,errsz,p,"branch out of reach or unaligned");
    }
    return 0;
}

int o2n_patch_apply(uint8_t *image, size_t text_size, size_t ro_off, size_t ro_size,
                    const char *name, const O2nPatch *patches, uint32_t count, bool *applied,
                    char *err, size_t errsz)
{
    for (uint32_t i=0; i<count; ++i) {
        const O2nPatch *p = patches+i;
        if (strcmp(name,p->module)) continue;
        size_t at = p->offset;
        bool in_text = at <= text_size && text_size-at >= 4;
        bool in_ro = at >= ro_off && ro_size >= 4 && at-ro_off <= ro_size-4;
        if (at%4 || (!in_text && !in_ro)) return error_at(err,errsz,p,"outside patchable regions");
        if (o2n_rd32(image+at) != p->old_word) return error_at(err,errsz,p,"original word differs");
    }
    int changed = 0;
    for (uint32_t i=0; i<count; ++i) {
        const O2nPatch *p = patches+i;
        if (strcmp(name,p->module)) continue;
        o2n_wr32(image+p->offset,p->new_word);
        if (applied) applied[i] = true;
        O2N_INFO("patch %s+0x%x %s",name,p->offset,p->note);
        ++changed;
    }
    return changed;
}

uint32_t o2n_cave_need(const O2nCode *code, const O2nPatch *patches, uint32_t count)
{
    uint32_t end = o2n_patch_cave_bytes(patches,count);
    uint32_t branches = o2n_patch_cave_bytes(code->branch,code->branch_count);
    if (branches > end) end = branches;
    return end > code->bytes ? end : code->bytes;
}

int o2n_code_place(const O2nCode *code, uint32_t *cave, uint32_t cave_bytes, O2nPatchTextFn text,
                   void *ctx, char *err, size_t errsz)
{
    if (code->bytes > cave_bytes || code->bytes > O2N_PATCH_CAVE_MAX ||
        code->branch_count > O2N_CODE_BRANCH_MAX) {
        if (err && errsz) o2n_strlcpy(err,"code exceeds cave",errsz);
        return -1;
    }
    uint32_t resolved[O2N_CODE_BRANCH_MAX];
    for (unsigned i=0; i<code->branch_count; ++i) {
        O2nPatch p = code->branch[i];
        if (o2n_patch_branches(&p,1,text,ctx,err,errsz)) return -1;
        resolved[i] = p.new_word;
    }
    for (unsigned offset=0; offset<code->bytes; offset+=4)
        if (o2n_code_has(code,offset)) cave[offset/4] = code->word[offset/4];
    for (unsigned i=0; i<code->branch_count; ++i)
        cave[code->branch[i].offset/4] = resolved[i];
    return 0;
}
