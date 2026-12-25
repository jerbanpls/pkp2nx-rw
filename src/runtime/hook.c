/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Hooks and probes: a function of the game is found by its name, and one of
   its instructions becomes a branch into the runtime.

   A branch reaches 128 MiB, the runtime can be further away. So the branch goes
   to a veneer in the patch area beside the game's code, and the veneer loads
   the full address. A hook's veneer never comes back. A probe's calls the
   runtime, runs the instruction that the branch took the place of, and goes on
   behind it.

   Looking a name up happens on game threads too: no C library here, and nothing
   static that changes. The images come from files, so no number in them is
   believed before it has been compared with the image's size. */

#include "o2n/hook.h"

#include "o2n/log.h"
#include "o2n/patch.h"
#include "o2n/util.h"

/* --- names in a module ---------------------------------------------------------- */

/* Elf64_Sym, by the offsets of its members */
enum { SYM_NAME = 0, SYM_INFO = 4, SYM_SECTION = 6, SYM_VALUE = 8, SYM_BYTES = 24 };
enum { SYM_OBJECT = 1, SYM_FUNCTION = 2 };

/* A table of the read-only segment; NULL if it is empty or not all there. */
static const uint8_t *ro_table(const uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                               uint32_t off, uint32_t size)
{
    const uint64_t at = (uint64_t)h->seg[1].mem_off + off;
    return size && at + size <= img_size ? img + at : NULL;
}

static uint64_t find_symbol(const uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                            const char *name, unsigned type)
{
    const uint8_t *sym = ro_table(img, img_size, h, h->dynsym_off, h->dynsym_size);
    const uint8_t *str = ro_table(img, img_size, h, h->dynstr_off, h->dynstr_size);
    const size_t len = o2n_strlen(name);
    if (!sym || !str || len >= h->dynstr_size) {
        return 0;
    }
    /* Where a string must begin at the latest for the name to fit. */
    const uint32_t last = h->dynstr_size - 1 - (uint32_t)len;
    for (uint32_t left = h->dynsym_size / SYM_BYTES; left; left--, sym += SYM_BYTES) {
        const uint32_t text = o2n_rd32(sym + SYM_NAME);
        if ((sym[SYM_INFO] & 15u) != type || text > last) {
            continue;
        }
        /* The end first: C++ names have long beginnings in common, but few
           strings end just where this one does. */
        if (str[text + len] != 0 || o2n_memcmp(str + text, name, len) != 0) {
            continue;
        }
        const uint64_t value = o2n_rd64(sym + SYM_VALUE);
        if (value && (sym[SYM_SECTION] | sym[SYM_SECTION + 1])) {
            return value;
        }
    }
    return 0;
}

uint64_t o2n_hook_find(const uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                       const char *name)
{
    return find_symbol(img, img_size, h, name, SYM_FUNCTION);
}

uint64_t o2n_hook_find_object(const uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                              const char *name)
{
    return find_symbol(img, img_size, h, name, SYM_OBJECT);
}

/* The variable has no name of its own in the game; the only way to it is the
   function that sets it: adrp xN, page; strb w0, [xN, #low]. */
uint64_t o2n_hook_set_by(const uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                         const char *setter)
{
    const uint64_t off = o2n_hook_find(img, img_size, h, setter);
    const uint64_t end = h->seg[0].size < img_size ? h->seg[0].size : img_size;
    if (!off || off % 4 || off > end || end - off < 8) {
        return 0;
    }
    const uint32_t adrp = o2n_rd32(img + off);
    const uint32_t strb = o2n_rd32(img + off + 4);
    const uint32_t low = strb >> 10 & 0xFFFu;
    const uint32_t base = adrp & 31u;
    if ((adrp & 0x9F000000u) != 0x90000000u || strb != (0x39000000u | low << 10 | base << 5)) {
        return 0;
    }
    /* 21 bits with a sign, the lowest two of them near the top of the word. A
       sum below 0 wraps and is too large then. */
    const uint64_t pages = (adrp >> 3 & 0x1FFFFCu) | (adrp >> 29 & 3u);
    const uint64_t page = (off >> 12) + (pages ^ 0x100000u) - 0x100000u;
    const uint64_t at = (page << 12) + low;
    return at < img_size ? at : 0;
}

/* --- veneers -------------------------------------------------------------------- */

/* The code of one kind. The target is the literal in its last two words. */
typedef struct {
    uint32_t words;
    uint32_t number;             /* the word with movz w17, #index */
    uint32_t moved;              /* where the game's instruction goes, with the
                                    branch back behind it; 0: not taken along */
    uint32_t code[O2N_PROBE_VENEER_WORDS];
} Veneer;

static const Veneer k_hook = {
    .words = O2N_HOOK_VENEER_WORDS,
    .number = 0,
    .code = {
        0x52800011,              /* movz w17, #index */
        0x58000070,              /* ldr  x16, target */
        0xD61F0200,              /* br   x16 */
    },
};

/* x16, x17 and x30 may be in use in the middle of a function, and the call
   changes them; o2n_probe_entry (hook_asm.s) finds them at sp. */
static const Veneer k_probe = {
    .words = O2N_PROBE_VENEER_WORDS,
    .number = 2,
    .moved = 7,
    .code = {
        0xA9BE47F0,              /* stp  x16, x17, [sp, #-32]! */
        0xF9000BFE,              /* str  x30, [sp, #16] */
        0x52800011,              /* movz w17, #index */
        0x580000F0,              /* ldr  x16, target */
        0xD63F0200,              /* blr  x16 */
        0xF9400BFE,              /* ldr  x30, [sp, #16] */
        0xA8C247F0,              /* ldp  x16, x17, [sp], #32 */
    },
};

/* Writes the veneer that will run at veneer_addr, and the branch to it for the
   instruction at site. */
static bool encode(const Veneer *kind, uint64_t site, uint32_t insn, uint64_t veneer_addr,
                   uint32_t index, uint64_t target, uint32_t *veneer, uint32_t *branch)
{
    if (!target || index > 0xFFFFu || veneer_addr % 8) {
        return false;
    }
    const uint32_t to_veneer = o2n_patch_branch(site, veneer_addr, false);
    if (!to_veneer) {
        return false;
    }
    *branch = to_veneer;
    for (uint32_t i = 0; i < kind->words; i++) {
        veneer[i] = kind->code[i];
    }
    veneer[kind->number] |= index << 5;
    o2n_wr64(veneer + kind->words - 2, target);
    if (!kind->moved) {
        return true;
    }
    const uint32_t back = kind->moved + 1;
    veneer[kind->moved] = insn;
    const uint32_t home = o2n_patch_branch(veneer_addr + 4 * back, site + 4, false);
    if (!home) {
        return false;
    }
    veneer[back] = home;
    return true;
}

bool o2n_hook_encode(uint64_t entry_addr, uint64_t veneer_addr, uint32_t index, uint64_t target,
                     uint32_t veneer[O2N_HOOK_VENEER_WORDS], uint32_t *entry_insn)
{
    return encode(&k_hook, entry_addr, 0, veneer_addr, index, target, veneer, entry_insn);
}

/* The top byte tells all of these apart (Arm ARM, A64 encoding index). The test
   program tools/host/modhook_test takes this function as it stands here. */
const char *o2n_probe_unmovable(uint32_t insn)
{
    const uint32_t top = insn >> 24;
    const char *why = NULL;
    if (top == 0xD4) {
        why = "a svc or other exception";
    } else if ((top & 0x7C) == 0x14 || (top & 0x7E) == 0x34 || (top & 0x7E) == 0x36 ||
               top == 0x54 || top == 0x55 || top == 0xD6 || top == 0xD7) {
        why = "a branch";
    } else if ((top & 0x1F) == 0x10) {
        why = "adr/adrp uses the pc";
    } else if ((top & 0x3B) == 0x18) {
        why = "a literal load uses the pc";
    } else if ((top & 0x3F) == 0x08) {
        why = "an exclusive load or store (the probe would clear the monitor)";
    }
    return why;
}

bool o2n_probe_encode(uint64_t at_addr, uint32_t insn, uint64_t veneer_addr, uint32_t index,
                      uint64_t target, uint32_t veneer[O2N_PROBE_VENEER_WORDS], uint32_t *at_insn)
{
    return !o2n_probe_unmovable(insn) &&
           encode(&k_probe, at_addr, insn, veneer_addr, index, target, veneer, at_insn);
}

/* --- into the code -------------------------------------------------------------- */

/* NULL, or why not. The branch comes last: a refusal leaves the image as it was
   and the patch area's words free. */
static const char *put_in(const Veneer *kind, uint8_t *site, uint64_t site_addr,
                          O2nRewriteTarget *t, uint32_t index, uint64_t target)
{
    const size_t place = t->patch_used + t->patch_used % 2;
    uint32_t branch;
    if (place > t->patch_cap || t->patch_cap - place < kind->words) {
        return "patch area full";
    }
    if (!encode(kind, site_addr, o2n_rd32(site), t->patch_addr + 4 * place, index, target,
                t->patch + place, &branch)) {
        return "veneer out of branch range";
    }
    t->patch_used = place + kind->words;
    o2n_wr32(site, branch);
    return NULL;
}

static bool in_text(uint64_t off, uint64_t text_size, char *err, size_t errsz)
{
    if (off < text_size && off % 4 == 0) {
        return true;
    }
    o2n_snprintf(err, errsz, "+0x%lx is not in text", (unsigned long)off);
    return false;
}

bool o2n_hook_install_at(uint8_t *img, uint64_t text_size, uint64_t img_addr, O2nRewriteTarget *t,
                         uint64_t off, uint32_t index, uint64_t target, char *err, size_t errsz)
{
    if (!in_text(off, text_size, err, errsz)) {
        return false;
    }
    const char *why = put_in(&k_hook, img + off, img_addr + off, t, index, target);
    if (why) {
        o2n_strlcpy(err, why, errsz);
    }
    return !why;
}

bool o2n_hook_install_probe_at(uint8_t *img, uint64_t text_size, uint64_t img_addr,
                               O2nRewriteTarget *t, uint64_t off, uint32_t index, uint64_t target,
                               char *err, size_t errsz)
{
    if (!in_text(off, text_size, err, errsz)) {
        return false;
    }
    const uint32_t insn = o2n_rd32(img + off);
    const char *why = o2n_probe_unmovable(insn);
    if (why) {
        o2n_snprintf(err, errsz, "the instruction there (0x%08x) cannot move: %s", insn, why);
        return false;
    }
    why = put_in(&k_probe, img + off, img_addr + off, t, index, target);
    if (why) {
        o2n_strlcpy(err, why, errsz);
    }
    return !why;
}

/* One hook, by the name of its function. 1: it is in now; 0: this module does
   not have the name; -1: refused, and *why is the reason. */
static int hook_by_name(const O2nHookImage *in, O2nRewriteTarget *t, const O2nHookDef *def,
                        uint32_t index, char why[96])
{
    const uint64_t off = o2n_hook_find(in->img, in->size, in->hdr, def->name);
    if (!off) {
        return 0;
    }
    if (!o2n_hook_install_at(in->img, in->hdr->seg[0].size, in->addr, t, off, index, def->target,
                             why, 96)) {
        return -1;
    }
    O2N_DEBUG("hook %s at +0x%lx", def->name, (unsigned long)off);
    return 1;
}

int o2n_hook_install(const O2nHookImage *in, O2nRewriteTarget *t, const O2nHookDef *defs,
                     uint32_t n, bool *done, char *err, size_t errsz)
{
    int count = 0;
    for (uint32_t i = 0; i < n; i++) {
        char why[96];
        /* Each name lives in one module; the others need not be searched. */
        const int is_in = done[i] ? 0 : hook_by_name(in, t, defs + i, i, why);
        if (is_in < 0) {
            o2n_snprintf(err, errsz, "hook %s: %s", defs[i].name, why);
            return -1;
        }
        if (is_in) {
            done[i] = true;
            count++;
        }
    }
    return count;
}
