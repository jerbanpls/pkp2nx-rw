/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/rewrite.h"
#include "o2n/util.h"

/* Instructions without operands. */
#define A64_UDF 0x00000000u
#define A64_CLREX 0xD5033F5Fu
#define A64_NOP 0xD503201Fu
#define A64_RET 0xD65F03C0u

#define REG_ZR 31u
#define REG_SP 31u

#define COND_EQ 0x0u
#define COND_NE 0x1u
#define COND_LO 0x3u
#define COND_HI 0x8u
#define COND_LT 0xBu
#define COND_GT 0xCu

#define OP_ADD 0x0B000000u
#define OP_BIC 0x0A200000u
#define OP_EOR 0x4A000000u
#define OP_ORR 0x2A000000u
#define OP_SUBS 0x6B000000u

#define E_MRS_NZCV(rt) (0xD53B4200u | (rt))
#define E_MSR_NZCV(rt) (0xD51B4200u | (rt))

typedef struct {
    uint32_t *out;
    size_t cap;
    size_t n;
    uint64_t base;
    bool overflow;
} Asm;

static uint32_t e_ldxr(unsigned sz, bool acq, unsigned rt, unsigned rn) {
    return 0x085F7C00u | (sz << 30) | (acq ? (1u << 15) : 0u) | (rn << 5) | rt;
}

static uint32_t e_stxr(unsigned sz, bool rel, unsigned ws, unsigned rt, unsigned rn) {
    return 0x08007C00u | (sz << 30) | (rel ? (1u << 15) : 0u) | (ws << 16) | (rn << 5) | rt;
}

static uint32_t e_ldxp(bool x, bool acq, unsigned rt, unsigned rt2, unsigned rn) {
    return 0x887F0000u | (x ? (1u << 30) : 0u) | (acq ? (1u << 15) : 0u) |
           (rt2 << 10) | (rn << 5) | rt;
}

static uint32_t e_stxp(bool x, bool rel, unsigned ws, unsigned rt, unsigned rt2, unsigned rn) {
    return 0x88200000u | (x ? (1u << 30) : 0u) | (rel ? (1u << 15) : 0u) |
           (ws << 16) | (rt2 << 10) | (rn << 5) | rt;
}

static uint32_t e_alu(uint32_t op32, bool sf, unsigned rd, unsigned rn, unsigned rm) {
    return op32 | (sf ? 0x80000000u : 0u) | (rm << 16) | (rn << 5) | rd;
}

static uint32_t e_mov(bool sf, unsigned rd, unsigned rm) {
    return e_alu(OP_ORR, sf, rd, REG_ZR, rm);
}

static uint32_t e_cmp(bool sf, unsigned rn, unsigned rm) {
    return e_alu(OP_SUBS, sf, REG_ZR, rn, rm);
}

static uint32_t e_ccmp(bool sf, unsigned rn, unsigned rm, unsigned nzcv, unsigned cond) {
    return (sf ? 0xFA400000u : 0x7A400000u) | (rm << 16) | (cond << 12) | (rn << 5) | nzcv;
}

static uint32_t e_csel(bool sf, unsigned rd, unsigned rn, unsigned rm, unsigned cond) {
    return (sf ? 0x9A800000u : 0x1A800000u) | (rm << 16) | (cond << 12) | (rn << 5) | rd;
}

static uint32_t e_ext(bool sign, unsigned sz, unsigned rd, unsigned rn) {
    uint32_t base = sign ? 0x13000000u : 0x53000000u;
    unsigned imms = (sz == 0) ? 7u : 15u;
    return base | (imms << 10) | (rn << 5) | rd;
}

static uint32_t e_stp_pre(unsigned rt, unsigned rt2, int off) {
    return 0xA9800000u | (((uint32_t)(off / 8) & 0x7Fu) << 15) |
           (rt2 << 10) | (REG_SP << 5) | rt;
}

static uint32_t e_stp_off(unsigned rt, unsigned rt2, int off) {
    return 0xA9000000u | (((uint32_t)(off / 8) & 0x7Fu) << 15) |
           (rt2 << 10) | (REG_SP << 5) | rt;
}

static uint32_t e_ldp_post(unsigned rt, unsigned rt2, int off) {
    return 0xA8C00000u | (((uint32_t)(off / 8) & 0x7Fu) << 15) |
           (rt2 << 10) | (REG_SP << 5) | rt;
}

static uint32_t e_ldp_off(unsigned rt, unsigned rt2, int off) {
    return 0xA9400000u | (((uint32_t)(off / 8) & 0x7Fu) << 15) |
           (rt2 << 10) | (REG_SP << 5) | rt;
}

static uint32_t e_ldr_off(unsigned rt, int off) {
    return 0xF9400000u | ((uint32_t)(off / 8) << 10) | (REG_SP << 5) | rt;
}

static uint32_t e_ldr_post(unsigned rt, int off) {
    return 0xF8400400u | (((uint32_t)off & 0x1FFu) << 12) | (REG_SP << 5) | rt;
}

static uint32_t e_add_imm(unsigned rd, unsigned rn, unsigned imm12) {
    return 0x91000000u | (imm12 << 10) | (rn << 5) | rd;
}

static uint32_t e_movz(bool sf, unsigned rd, unsigned imm16) {
    return (sf ? 0xD2800000u : 0x52800000u) | (imm16 << 5) | rd;
}

static uint32_t e_mul(unsigned rd, unsigned rn, unsigned rm) {
    return 0x9B007C00u | (rm << 16) | (rn << 5) | rd;
}

static uint32_t e_udiv(unsigned rd, unsigned rn, unsigned rm) {
    return 0x9AC00800u | (rm << 16) | (rn << 5) | rd;
}

static bool is_lse_amo(uint32_t i) {
    return (i & 0x3F200C00u) == 0x38200000u;
}

static bool is_cas(uint32_t i) {
    return (i & 0x3FA07C00u) == 0x08A07C00u;
}

static bool is_casp(uint32_t i) {
    return (i & 0xBFA07C00u) == 0x08207C00u;
}

static bool is_tick_read(uint32_t i) {
    uint32_t op = i & 0xFFFFFFE0u;
    return (op == 0xD53BE020u || op == 0xD53BE040u) && (i & 31u) != REG_ZR;
}

static void put(Asm *a, uint32_t w) {
    if (a->n < a->cap)
        a->out[a->n] = w;
    else
        a->overflow = true;
    a->n++;
}

static uint64_t pc(const Asm *a) {
    return a->base + (uint64_t)a->n * 4u;
}

static bool branch_ok(int64_t delta, unsigned bits) {
    int64_t lim = 1LL << (bits + 2u);
    return (delta & 3) == 0 && delta >= -lim && delta < lim;
}

static bool put_b(Asm *a, uint64_t target) {
    int64_t d = (int64_t)(target - pc(a));
    if (!branch_ok(d, 25u))
        return false;
    put(a, 0x14000000u | ((uint32_t)(d >> 2) & 0x3FFFFFFu));
    return true;
}

static void put_cbnz_w(Asm *a, unsigned rt, uint64_t target) {
    int64_t d = (int64_t)(target - pc(a));
    put(a, 0x35000000u | (((uint32_t)(d >> 2) & 0x7FFFFu) << 5) | rt);
}

static int pick_scratch_mask(unsigned *out, int count, uint32_t avoid) {
    static const unsigned pool[] = {9, 10, 11, 12, 13, 14, 15, 16, 17};
    int got = 0;
    for (size_t i = 0; i < O2N_ARRAY_SIZE(pool) && got < count; i++) {
        unsigned r = pool[i];
        if (avoid & (1u << r))
            continue;
        out[got++] = r;
    }
    return got == count ? 0 : -1;
}

static int pick_scratch(unsigned *out, int count, unsigned a0, unsigned a1, unsigned a2) {
    return pick_scratch_mask(out, count, (1u << a0) | (1u << a1) | (1u << a2));
}

/* The scratch registers go to the stack in pairs, the odd one with xzr. */
static int save_scratch(Asm *a, const unsigned *regs, int count) {
    const int frame = (count + 1) / 2 * 16;
    for (int k = 0; k < count; k += 2) {
        const unsigned second = k + 1 < count ? regs[k + 1] : REG_ZR;
        put(a, k == 0 ? e_stp_pre(regs[0], second, -frame) : e_stp_off(regs[k], second, k * 8));
    }
    return frame;
}

static void restore_scratch(Asm *a, const unsigned *regs, int count, int frame) {
    int pairs = (count + 1) / 2;
    for (int p = pairs - 1; p >= 0; p--) {
        bool single = (p * 2 + 1 >= count);
        unsigned r1 = regs[p * 2];
        if (p == 0) {
            if (single)
                put(a, e_ldr_post(r1, frame));
            else
                put(a, e_ldp_post(r1, regs[1], frame));
        } else {
            if (single)
                put(a, e_ldr_off(r1, p * 16));
            else
                put(a, e_ldp_off(r1, regs[p * 2 + 1], p * 16));
        }
    }
}

/* A stub around an exclusive pair begins and ends alike: enter saves r and,
   as the stack pointer moved, puts what it was into addr if the site's address
   is sp; leave puts r back and branches to ret. */
static int enter(Asm *a, const unsigned *r, int count, bool on_sp, unsigned addr) {
    const int frame = save_scratch(a, r, count);
    if (on_sp)
        put(a, e_add_imm(addr, REG_SP, (unsigned)frame));
    return frame;
}

static bool leave(Asm *a, const unsigned *r, int count, int frame, uint64_t ret) {
    restore_scratch(a, r, count, frame);
    return put_b(a, ret);
}

/* A branch whose target comes later: hole leaves its word out, and branch_here
   writes it, to where the stub has got to (cond COND_ALWAYS: b, or else b.cond). */
#define COND_ALWAYS 0xEu

static size_t hole(Asm *a) {
    put(a, 0u);
    return a->n - 1u;
}

static void branch_here(Asm *a, size_t at, unsigned cond) {
    const uint32_t words = (uint32_t)(a->n - at);
    if (at >= a->cap)
        return;
    if (cond == COND_ALWAYS)
        a->out[at] = 0x14000000u | (words & 0x3FFFFFFu);
    else
        a->out[at] = 0x54000000u | ((words & 0x7FFFFu) << 5) | cond;
}

static bool emit_lse_amo(Asm *a, uint32_t i, uint64_t ret) {
    static const unsigned cond[4] = {COND_GT, COND_LT, COND_HI, COND_LO};
    unsigned sz = i >> 30;
    bool acq = ((i >> 23) & 1u) != 0;
    bool rel = ((i >> 22) & 1u) != 0;
    unsigned rs = (i >> 16) & 31u;
    bool swp = ((i >> 15) & 1u) != 0;
    unsigned opc = (i >> 12) & 7u;
    unsigned rn = (i >> 5) & 31u;
    unsigned rt = i & 31u;
    bool minmax = !swp && opc >= 4u;
    bool sf = (sz == 3u);
    bool narrow = (sz < 2u);

    unsigned r[8];
    int count = 3 + (rn == REG_SP ? 1 : 0) + (minmax ? 1 : 0) + (minmax && narrow ? 2 : 0);
    if (pick_scratch(r, count, rs, rt, rn) != 0)
        return false;

    int idx = 0;
    unsigned t_old = r[idx++];
    unsigned t_new = r[idx++];
    unsigned t_st = r[idx++];
    unsigned t_addr = (rn == REG_SP) ? r[idx++] : rn;
    unsigned t_flags = minmax ? r[idx++] : 0;
    unsigned t_ca = (minmax && narrow) ? r[idx++] : 0;
    unsigned t_cb = (minmax && narrow) ? r[idx++] : 0;

    const int frame = enter(a, r, count, rn == REG_SP, t_addr);
    if (minmax)
        put(a, E_MRS_NZCV(t_flags)); /* the compare below is not the game's */

    const uint64_t again = pc(a);
    put(a, e_ldxr(sz, acq, t_old, t_addr));
    static const uint32_t op[4] = {OP_ADD, OP_BIC, OP_EOR, OP_ORR}; /* ldadd, ldclr, ldeor, ldset */
    if (minmax) {
        const bool sign = opc < 6u; /* ldsmax, ldsmin; then ldumax, ldumin */
        if (narrow) {
            put(a, sign ? e_ext(true, sz, t_ca, t_old) : e_mov(false, t_ca, t_old));
            put(a, e_ext(sign, sz, t_cb, rs));
        }
        put(a, narrow ? e_cmp(false, t_ca, t_cb) : e_cmp(sf, t_old, rs));
        put(a, e_csel(sf, t_new, t_old, rs, cond[opc - 4u]));
    } else if (!swp) {
        put(a, e_alu(op[opc], sf, t_new, t_old, rs));
    }
    put(a, e_stxr(sz, rel, t_st, swp ? rs : t_new, t_addr));
    put_cbnz_w(a, t_st, again);

    if (rt != REG_ZR)
        put(a, e_mov(sf, rt, t_old));
    if (minmax)
        put(a, E_MSR_NZCV(t_flags));
    return leave(a, r, count, frame, ret);
}

static bool emit_cas(Asm *a, uint32_t i, uint64_t ret) {
    unsigned sz = i >> 30;
    bool acq = ((i >> 22) & 1u) != 0;
    bool rel = ((i >> 15) & 1u) != 0;
    unsigned rs = (i >> 16) & 31u;
    unsigned rn = (i >> 5) & 31u;
    unsigned rt = i & 31u;
    bool sf = (sz == 3u);
    bool narrow = (sz < 2u);

    unsigned r[6];
    int count = 3 + (rn == REG_SP ? 1 : 0) + (narrow ? 1 : 0);
    if (pick_scratch(r, count, rs, rt, rn) != 0)
        return false;

    int idx = 0;
    unsigned t_old = r[idx++];
    unsigned t_st = r[idx++];
    unsigned t_flags = r[idx++];
    unsigned t_addr = (rn == REG_SP) ? r[idx++] : rn;
    unsigned t_cmp = narrow ? r[idx++] : rs;

    const int frame = enter(a, r, count, rn == REG_SP, t_addr);
    put(a, E_MRS_NZCV(t_flags));
    if (narrow) /* the load zero-extends, so must what it is compared with be */
        put(a, e_ext(false, sz, t_cmp, rs));

    const uint64_t again = pc(a);
    put(a, e_ldxr(sz, acq, t_old, t_addr));
    put(a, e_cmp(sf, t_old, t_cmp));
    const size_t to_differs = hole(a);
    put(a, e_stxr(sz, rel, t_st, rt, t_addr));
    put_cbnz_w(a, t_st, again);
    const size_t to_end = hole(a);

    branch_here(a, to_differs, COND_NE);
    put(a, A64_CLREX); /* no store ends the exclusive access */

    branch_here(a, to_end, COND_ALWAYS);
    if (rs != REG_ZR)
        put(a, e_mov(sf, rs, t_old));
    put(a, E_MSR_NZCV(t_flags));
    return leave(a, r, count, frame, ret);
}

static bool emit_casp(Asm *a, uint32_t i, uint64_t ret) {
    bool x = ((i >> 30) & 1u) != 0;
    bool acq = ((i >> 22) & 1u) != 0;
    bool rel = ((i >> 15) & 1u) != 0;
    unsigned rs = (i >> 16) & 31u;
    unsigned rn = (i >> 5) & 31u;
    unsigned rt = i & 31u;
    if ((rs | rt) & 1u)
        return false;
    unsigned rs2 = rs + 1u;
    unsigned rt2 = rt + 1u;

    unsigned r[6];
    int count = 4 + (rn == REG_SP ? 1 : 0);
    uint32_t avoid = (1u << rs) | (1u << rs2) | (1u << rt) | (1u << rt2) | (1u << rn);
    if (pick_scratch_mask(r, count, avoid) != 0)
        return false;

    int idx = 0;
    unsigned t_lo = r[idx++];
    unsigned t_hi = r[idx++];
    unsigned t_st = r[idx++];
    unsigned t_flags = r[idx++];
    unsigned t_addr = (rn == REG_SP) ? r[idx++] : rn;

    const int frame = enter(a, r, count, rn == REG_SP, t_addr);
    put(a, E_MRS_NZCV(t_flags));

    const uint64_t again = pc(a);
    put(a, e_ldxp(x, acq, t_lo, t_hi, t_addr));
    put(a, e_cmp(x, t_lo, rs));
    put(a, e_ccmp(x, t_hi, rs2, 0u, COND_EQ)); /* equal only if both halves are */
    const size_t to_differs = hole(a);
    put(a, e_stxp(x, rel, t_st, rt, rt2, t_addr));
    put_cbnz_w(a, t_st, again);
    const size_t to_end = hole(a);

    /* The pair was read as one only if a store of it succeeds: write it back. */
    branch_here(a, to_differs, COND_NE);
    put(a, e_stxp(x, rel, t_st, t_lo, t_hi, t_addr));
    put_cbnz_w(a, t_st, again);

    branch_here(a, to_end, COND_ALWAYS);
    const unsigned was[2] = {t_lo, t_hi}; /* what memory held goes to rs, rs + 1 */
    for (unsigned k = 0; k < 2u; k++)
        put(a, e_mov(x, rs + k, was[k]));
    put(a, E_MSR_NZCV(t_flags));
    return leave(a, r, count, frame, ret);
}

static bool emit_tick(Asm *a, uint32_t i, uint64_t ret) {
    unsigned rd = i & 31u;
    unsigned r[2];
    if (pick_scratch(r, 2, rd, REG_ZR, REG_ZR) != 0)
        return false;

    put(a, i);
    put(a, e_stp_pre(r[0], r[1], -16));
    put(a, e_movz(true, r[0], 625u));
    put(a, e_mul(rd, rd, r[0]));
    put(a, e_movz(true, r[0], 384u));
    put(a, e_udiv(rd, rd, r[0])); /* 625 / 384: 19.2 MHz to 31.25 MHz */
    put(a, e_ldp_post(r[0], r[1], 16));
    return put_b(a, ret);
}

static bool emit_svc(Asm *a, uint32_t i, uint64_t ret, uint64_t gate) {
    unsigned imm = (i >> 5) & 0xFFFFu;
    put(a, (uint32_t)gate);
    put(a, (uint32_t)(gate >> 32));
    put(a, e_stp_pre(29u, 30u, -16));
    put(a, e_movz(false, 16u, imm));
    put(a, 0x58000000u | ((((uint32_t)-4) & 0x7FFFFu) << 5) | 17u);
    put(a, 0xD63F0000u | (17u << 5));
    put(a, e_ldp_post(29u, 30u, 16));
    return put_b(a, ret);
}

int o2n_rewrite_classify(uint32_t i, const O2nRewriteOptions *opt) {
    if ((i & 0xFFFFFBFFu) == 0xD65F0BFFu)
        return O2N_SITE_RET_PAC;
    if ((i & 0xFEDFF800u) == 0xD61F0800u)
        return O2N_SITE_RET_PAC;
    if ((i & 0xFFFFC000u) == 0xDAC10000u)
        return O2N_SITE_NOP;
    if ((i & 0xFFFFFBE0u) == 0xDAC143E0u)
        return O2N_SITE_NOP;
    if ((i & 0xFFE0FC00u) == 0x9AC03000u)
        return O2N_SITE_UNSUPPORTED;
    if ((i & 0xFF200400u) == 0xF8200400u)
        return O2N_SITE_UNSUPPORTED;
    if ((i & 0xFFFFFBFFu) == 0xD69F0BFFu)
        return O2N_SITE_UNSUPPORTED;

    if ((i & 0xFFE00C00u) == 0xD9200800u)
        return O2N_SITE_NOP;
    if ((i & 0xFF200000u) == 0xD9200000u)
        return O2N_SITE_UNSUPPORTED;
    if ((i & 0xFFE0F800u) == 0x9AC01000u)
        return O2N_SITE_UNSUPPORTED;
    if ((i & 0x7FC0C000u) == 0x51800000u)
        return O2N_SITE_UNSUPPORTED;
    if (i == 0xD50330FFu)
        return O2N_SITE_NOP;

    if (is_lse_amo(i)) {
        unsigned o3 = (i >> 15) & 1u;
        unsigned opc = (i >> 12) & 7u;
        unsigned a = (i >> 23) & 1u;
        unsigned r = (i >> 22) & 1u;
        unsigned rs = (i >> 16) & 31u;
        if (!o3 || opc == 0u)
            return O2N_SITE_LSE;
        if (opc == 4u && a && !r && rs == 31u)
            return O2N_SITE_RCPC;
        return O2N_SITE_UNSUPPORTED;
    }
    if (is_cas(i))
        return O2N_SITE_LSE;
    if (is_casp(i))
        return (((i >> 16) | i) & 1u) ? O2N_SITE_UNSUPPORTED : O2N_SITE_LSE;
    if ((i & 0x3F200C00u) == 0x19000000u)
        return O2N_SITE_UNSUPPORTED;

    if ((i & 0xFFE0001Fu) == 0xD4000001u)
        return O2N_SITE_SVC;

    if (opt != NULL && opt->scale_ticks && is_tick_read(i))
        return O2N_SITE_TICK;

    return O2N_SITE_NONE;
}

uint32_t o2n_rewrite_inplace(uint32_t i) {
    if ((i & 0xFFFFFBFFu) == 0xD65F0BFFu)
        return A64_RET;
    if ((i & 0xFEDFF800u) == 0xD61F0800u) {
        unsigned rn = (i >> 5) & 31u;
        return (((i >> 21) & 1u) ? 0xD63F0000u : 0xD61F0000u) | (rn << 5);
    }
    if (is_lse_amo(i)) {
        unsigned sz = i >> 30;
        unsigned rn = (i >> 5) & 31u;
        unsigned rt = i & 31u;
        return 0x08DFFC00u | (sz << 30) | (rn << 5) | rt;
    }
    return A64_NOP;
}

size_t o2n_rewrite_stub_words(uint32_t insn, const O2nRewriteOptions *opt) {
    switch (o2n_rewrite_classify(insn, opt)) {
    case O2N_SITE_LSE: return 24u;
    case O2N_SITE_SVC: return 10u;
    case O2N_SITE_TICK: return 8u;
    default: return 0u;
    }
}

long o2n_rewrite_emit(uint32_t insn, uint64_t site_addr, uint64_t stub_addr,
                      const O2nRewriteOptions *opt,
                      uint32_t *out, size_t cap, size_t *used) {
    Asm a = {out, cap, 0u, stub_addr, false};
    uint64_t ret = site_addr + 4u;
    long entry = 0;
    bool ok = false;

    const int kind = o2n_rewrite_classify(insn, opt);
    if (kind == O2N_SITE_LSE) {
        bool (*const emit)(Asm *, uint32_t, uint64_t) =
            is_casp(insn) ? emit_casp : is_cas(insn) ? emit_cas : emit_lse_amo;
        ok = emit(&a, insn, ret);
    } else if (kind == O2N_SITE_TICK) {
        ok = emit_tick(&a, insn, ret);
    } else if (kind == O2N_SITE_SVC) {
        /* Its first two words are data, on an 8-byte boundary. */
        if ((pc(&a) & 7u) != 0u)
            put(&a, A64_UDF);
        entry = (long)a.n + 2;
        ok = emit_svc(&a, insn, ret, opt ? opt->gate_entry : 0u);
    }

    *used = a.n;
    return (!ok || a.overflow) ? -1 : entry;
}

void o2n_rewrite_scan(const uint32_t *text, size_t words,
                      const O2nRewriteOptions *opt, O2nRewriteStats *st) {
    *st = (O2nRewriteStats){0};
    for (size_t k = 0; k < words; k++) {
        const uint32_t i = text[k];
        const int kind = o2n_rewrite_classify(i, opt);
        if (kind == O2N_SITE_NONE)
            continue;
        if (kind == O2N_SITE_UNSUPPORTED) {
            if (st->unsupported++ == 0u) {
                st->first_unsupported_insn = i;
                st->first_unsupported_off = (uint32_t)(k * 4u);
            }
            continue;
        }
        st->patch_words += o2n_rewrite_stub_words(i, opt);
        st->sites[kind]++;
        if (kind == O2N_SITE_SVC) {
            unsigned imm = (i >> 5) & 0xFFu;
            st->svc_seen[imm / 8u] |= (uint8_t)(1u << (imm % 8u));
        }
    }
}

int o2n_rewrite_apply(O2nRewriteTarget *t, const O2nRewriteOptions *opt,
                      O2nRewriteStats *st, char *err, size_t errsz) {
    o2n_rewrite_scan(t->text, t->text_words, opt, st);
    if (st->unsupported != 0u) {
        o2n_snprintf(err, errsz, "%u unsupported instruction(s); first %08x at text+0x%x",
                     st->unsupported, st->first_unsupported_insn, st->first_unsupported_off);
        return -1;
    }

    const size_t before = t->patch_used;
    for (size_t k = 0; k < t->text_words; k++) {
        const uint32_t i = t->text[k];
        const int kind = o2n_rewrite_classify(i, opt);
        const bool one_word = kind == O2N_SITE_RCPC || kind == O2N_SITE_NOP ||
                              kind == O2N_SITE_RET_PAC;
        if (one_word)
            t->text[k] = o2n_rewrite_inplace(i);
        if (one_word || kind < 0)
            continue;
        uint64_t site = t->text_addr + (uint64_t)k * 4u;
        uint64_t stub = t->patch_addr + (uint64_t)t->patch_used * 4u;
        size_t used = 0u;
        long entry = o2n_rewrite_emit(i, site, stub, opt,
                                      t->patch + t->patch_used,
                                      t->patch_cap - t->patch_used, &used);
        if (entry < 0) {
            const char *why = (t->patch_used + used > t->patch_cap)
                                  ? "patch area full"
                                  : "out of branch range";
            o2n_snprintf(err, errsz, "cannot emit stub for %08x at text+0x%zx (%s)",
                         i, k * 4u, why);
            return -1;
        }
        int64_t d = (int64_t)(stub + (uint64_t)entry * 4u - site);
        if (!branch_ok(d, 25u)) {
            o2n_snprintf(err, errsz, "stub for text+0x%zx is out of branch range", k * 4u);
            return -1;
        }
        t->patch_used += used;
        t->text[k] = 0x14000000u | ((uint32_t)(d >> 2) & 0x3FFFFFFu); /* b entry */
    }
    st->patch_words = t->patch_used - before;
    return 0;
}

const char *o2n_site_kind_name(int kind) {
    static const char *const names[O2N_SITE_KINDS] = {
        "ret_pac", "nop", "rcpc", "lse", "svc", "tick"
    };
    if (kind >= 0 && kind < O2N_SITE_KINDS)
        return names[kind];
    if (kind == O2N_SITE_UNSUPPORTED)
        return "unsupported";
    return "none";
}
