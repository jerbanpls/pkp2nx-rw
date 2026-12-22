/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/hook.h"

#include "o2n/log.h"
#include "o2n/util.h"

static uint64_t find_dyn_sym(const uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                             const char *name, uint8_t want_type)
{
    if (!h->dynsym_size || !h->dynstr_size)
        return 0;

    uint64_t sym_off = (uint64_t)h->seg[1].mem_off + h->dynsym_off;
    uint64_t str_off = (uint64_t)h->seg[1].mem_off + h->dynstr_off;
    if (sym_off > img_size || h->dynsym_size > img_size - sym_off)
        return 0;
    if (str_off > img_size || h->dynstr_size > img_size - str_off)
        return 0;

    size_t nlen = o2n_strlen(name);
    for (uint64_t off = 0; off + 24u <= h->dynsym_size; off += 24u) {
        const uint8_t *e = img + sym_off + off;
        uint32_t st_name = o2n_rd32(e);
        uint8_t st_info  = e[4];
        uint16_t shndx   = (uint16_t)(e[6] | ((uint16_t)e[7] << 8));
        uint64_t val     = o2n_rd64(e + 8);
        if (shndx == 0 || val == 0 || (st_info & 0xFu) != want_type)
            continue;
        if (st_name >= h->dynstr_size || nlen + 1u > h->dynstr_size - st_name)
            continue;
        const char *sname = (const char *)(img + str_off + st_name);
        if (sname[nlen] == '\0' && o2n_memcmp(sname, name, nlen) == 0)
            return val;
    }
    return 0;
}

static bool encode_branch(uint64_t from, uint64_t to, uint32_t *out)
{
    if ((from & 3u) || (to & 3u))
        return false;
    int64_t diff = (int64_t)(to - from);
    if (diff < -(1LL << 27) || diff >= (1LL << 27))
        return false;
    *out = 0x14000000u | (((uint32_t)(diff >> 2)) & 0x03FFFFFFu);
    return true;
}

uint64_t o2n_hook_reserve_words(uint32_t n)
{
    return (uint64_t)n * O2N_HOOK_VENEER_WORDS + 2u;
}

uint64_t o2n_probe_reserve_words(uint32_t n)
{
    return (uint64_t)n * O2N_PROBE_VENEER_WORDS + 2u;
}

uint64_t o2n_hook_find(const uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                       const char *name)
{
    return find_dyn_sym(img, img_size, h, name, 2u);
}

uint64_t o2n_hook_find_object(const uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                              const char *name)
{
    return find_dyn_sym(img, img_size, h, name, 1u);
}

/* A setter `name` that is adrp and strb: where in the image its global is; else 0. */
uint64_t o2n_hook_setter_global(const uint8_t *img, uint64_t img_size, uint64_t mem_size,
                                const O2nNsoHeader *h, const char *name)
{
    const uint64_t off = o2n_hook_find(img, img_size, h, name);
    const uint64_t end = off + 2u * 4u;
    if (off == 0 || off % 4u != 0 || end > h->seg[0].size || end > img_size)
        return 0;

    uint32_t i0 = o2n_rd32(img + off);
    uint32_t i1 = o2n_rd32(img + off + 4u);
    if ((i0 & 0x9F000000u) != 0x90000000u)
        return 0;
    uint32_t reg = i0 & 0x1Fu;
    if ((i1 & 0xFFC003FFu) != (0x39000000u | (reg << 5)))
        return 0;

    uint32_t immlo = (i0 >> 29) & 0x3u;
    uint32_t immhi = (i0 >> 5) & 0x7FFFFu;
    int64_t imm21  = (int64_t)((immhi << 2) | immlo);
    if (imm21 & (1LL << 20))
        imm21 -= (1LL << 21);

    uint64_t page = (off & ~0xFFFULL) + (uint64_t)(imm21 << 12);
    uint64_t addr = page + ((i1 >> 10) & 0xFFFu);
    return (addr > 0 && addr < mem_size) ? addr : 0;
}

/* The two literal words that `ldr x16` in a veneer reads. */
static void put_target(uint32_t words[2], uint64_t target)
{
    words[1] = (uint32_t)(target >> 32);
    words[0] = (uint32_t)target;
}

bool o2n_hook_encode(uint64_t entry_addr, uint64_t veneer_addr, uint32_t index, uint64_t target,
                     uint32_t veneer[O2N_HOOK_VENEER_WORDS], uint32_t *entry_insn)
{
    if ((entry_addr & 3u) || (veneer_addr & 7u) || index > 0xFFFFu || !target)
        return false;
    if (!encode_branch(entry_addr, veneer_addr, entry_insn))
        return false;

    veneer[0] = 0x52800011u | (index << 5); /* mov w17, #index */
    veneer[1] = 0x58000070u;                /* ldr x16, [the target below] */
    veneer[2] = 0xD61F0200u;                /* br x16 */
    veneer[3] = 0u;
    put_target(&veneer[4], target);
    return true;
}

/* Why an instruction cannot run at another address, or with a call before it;
   NULL: it can. */
const char *o2n_probe_unmovable(uint32_t insn)
{
    static const char k_branch[] = "a branch";
    static const struct {
        uint32_t mask, bits;
        const char *why;
    } k_fixed[] = {
        {0x1F000000u, 0x10000000u, "adr/adrp uses the pc"},
        {0x3B000000u, 0x18000000u, "a literal load uses the pc"},
        {0x7C000000u, 0x14000000u, k_branch}, /* b, bl */
        {0x7E000000u, 0x34000000u, k_branch}, /* cbz, cbnz */
        {0x7E000000u, 0x36000000u, k_branch}, /* tbz, tbnz */
        {0xFE000000u, 0x54000000u, k_branch}, /* b.cond */
        {0xFE000000u, 0xD6000000u, k_branch}, /* br, blr, ret */
        {0xFF000000u, 0xD4000000u, "a svc or other exception"},
        {0x3F000000u, 0x08000000u,
         "an exclusive load or store (the probe would clear the monitor)"},
    };
    for (size_t i = 0; i < sizeof(k_fixed) / sizeof(k_fixed[0]); i++) {
        if ((insn & k_fixed[i].mask) == k_fixed[i].bits)
            return k_fixed[i].why;
    }
    return NULL;
}

bool o2n_probe_encode(uint64_t at_addr, uint32_t insn, uint64_t veneer_addr, uint32_t index,
                      uint64_t target, uint32_t veneer[O2N_PROBE_VENEER_WORDS], uint32_t *at_insn)
{
    if ((veneer_addr & 7u) || index > 0xFFFFu || !target)
        return false;
    if (o2n_probe_unmovable(insn) != NULL)
        return false;

    uint32_t back = 0;
    if (!encode_branch(at_addr, veneer_addr, at_insn) ||
        !encode_branch(veneer_addr + 32u, at_addr + 4u, &back))
        return false;

    veneer[0]  = 0xA9BE47F0u;
    veneer[1]  = 0xF9000BFEu;
    veneer[2]  = 0x52800011u | (index << 5);
    veneer[3]  = 0x58000000u | (7u << 5) | 16u;
    veneer[4]  = 0xD63F0200u;
    veneer[5]  = 0xF9400BFEu;
    veneer[6]  = 0xA8C247F0u;
    veneer[7]  = insn;
    veneer[8]  = back;
    veneer[9]  = 0u;
    put_target(&veneer[10], target);
    return true;
}

static bool in_text(uint64_t off, uint64_t text_size, char *err, size_t errsz)
{
    if (off < text_size && off % 4u == 0)
        return true;
    o2n_snprintf(err, errsz, "+0x%lx is not in text", (unsigned long)off);
    return false;
}

/* The patch area's next word that a veneer of n words can start at: its literal
   is 8 bytes, so an even one. SIZE_MAX: no room. */
static size_t veneer_place(const O2nRewriteTarget *t, size_t n, char *err, size_t errsz)
{
    const size_t at = t->patch_used + t->patch_used % 2u;
    if (at + n <= t->patch_cap)
        return at;
    o2n_snprintf(err, errsz, "patch area full");
    return SIZE_MAX;
}

/* The end of both installs: branch is what goes over the game's instruction at
   off, if the veneer could be made. */
static bool veneer_done(uint8_t *img, uint64_t off, uint32_t branch, bool made,
                        O2nRewriteTarget *t, size_t used, char *err, size_t errsz)
{
    if (!made) {
        o2n_snprintf(err, errsz, "veneer out of branch range");
        return false;
    }
    t->patch_used = used;
    o2n_wr32(img + off, branch);
    return true;
}

bool o2n_hook_install_probe_at(uint8_t *img, uint64_t text_size, uint64_t img_addr,
                               O2nRewriteTarget *t, uint64_t off, uint32_t index, uint64_t target,
                               char *err, size_t errsz)
{
    if (!in_text(off, text_size, err, errsz))
        return false;
    const uint32_t insn = o2n_rd32(img + off);
    const char *const fixed = o2n_probe_unmovable(insn);
    if (fixed) {
        o2n_snprintf(err, errsz, "the instruction there (0x%08x) cannot move: %s", insn, fixed);
        return false;
    }
    const size_t at = veneer_place(t, O2N_PROBE_VENEER_WORDS, err, errsz);
    if (at == SIZE_MAX)
        return false;
    uint32_t branch = 0;
    const bool made = o2n_probe_encode(img_addr + off, insn, t->patch_addr + at * 4u, index,
                                       target, t->patch + at, &branch);
    return veneer_done(img, off, branch, made, t, at + O2N_PROBE_VENEER_WORDS, err, errsz);
}

bool o2n_hook_install_at(uint8_t *img, uint64_t text_size, uint64_t img_addr, O2nRewriteTarget *t,
                         uint64_t off, uint32_t index, uint64_t target, char *err, size_t errsz)
{
    if (!in_text(off, text_size, err, errsz))
        return false;
    const size_t at = veneer_place(t, O2N_HOOK_VENEER_WORDS, err, errsz);
    if (at == SIZE_MAX)
        return false;
    uint32_t branch = 0;
    const bool made = o2n_hook_encode(img_addr + off, t->patch_addr + at * 4u, index, target,
                                      t->patch + at, &branch);
    return veneer_done(img, off, branch, made, t, at + O2N_HOOK_VENEER_WORDS, err, errsz);
}

int o2n_hook_install(uint8_t *img, uint64_t img_size, const O2nNsoHeader *h, uint64_t img_addr,
                     O2nRewriteTarget *t, const O2nHookDef *defs, uint32_t n, bool *installed,
                     char *err, size_t errsz)
{
    int count = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (installed[i])
            continue;
        uint64_t off = o2n_hook_find(img, img_size, h, defs[i].name);
        if (!off)
            continue;

        char inner[96];
        if (!o2n_hook_install_at(img, h->seg[0].size, img_addr, t, off, i,
                                 defs[i].target, inner, sizeof(inner))) {
            o2n_snprintf(err, errsz, "hook %s: %s", defs[i].name, inner);
            return -1;
        }
        installed[i] = true;
        ++count;
        O2N_DEBUG("hook %s at +0x%lx", defs[i].name, (unsigned long)off);
    }
    return count;
}
