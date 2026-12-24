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

/* Opcodes, all with their operands zero. Those of the first group are the 32-bit
   form: bit 31 (SF) makes them work on x registers. */
enum {
    OP_ADD = 0x0B000000,
    OP_BIC = 0x0A200000,
    OP_ORR = 0x2A000000,
    OP_EOR = 0x4A000000,
    OP_SUBS = 0x6B000000,
    OP_CCMP = 0x7A400000,
    OP_CSEL = 0x1A800000,
    OP_MOVZ = 0x52800000,
    OP_UXT = 0x53000000,
    OP_SXT = 0x13000000,
};
#define OP_MUL_X 0x9B007C00u
#define OP_UDIV_X 0x9AC00800u
#define OP_ADD_IMM_X 0x91000000u
#define OP_LDR_X 0xF9400000u       /* [sp, #imm] */
#define OP_LDR_X_POST 0xF8400400u  /* [sp], #imm */
#define OP_LDR_X_LIT 0x58000000u   /* a word near the pc */
#define OP_STP_X 0xA8000000u       /* a pair; with one of these: */
#define OP_PAIR_POST (1u << 23)    /* [sp], #imm */
#define OP_PAIR_AT (2u << 23)      /* [sp, #imm] */
#define OP_PAIR_PRE (3u << 23)     /* [sp, #imm]! */
#define OP_PAIR_LOAD (1u << 22)    /* and ldp */
#define OP_B 0x14000000u
#define OP_BCOND 0x54000000u
#define OP_CBNZ_W 0x35000000u
#define OP_BR 0xD61F0000u
#define OP_BLR 0xD63F0000u
#define OP_MRS_NZCV 0xD53B4200u
#define OP_MSR_NZCV 0xD51B4200u
#define SF(x) ((uint32_t)(x) << 31)

/* The fields that nearly every instruction has. */
#define RD(r) ((uint32_t)(r))
#define RN(r) ((uint32_t)(r) << 5)
#define RT2(r) ((uint32_t)(r) << 10)
#define RM(r) ((uint32_t)(r) << 16)
#define COND(c) ((uint32_t)(c) << 12)

/* n bits of an instruction from bit `low` on */
static uint32_t field(uint32_t insn, unsigned low, unsigned n) {
    return insn >> low & ((1u << n) - 1u);
}

/* A signed number as an instruction's field of n bits. */
static uint32_t in_bits(int64_t v, unsigned n) {
    return (uint32_t)v & ((1u << n) - 1u);
}

/* The next instruction goes to `base`, where the stub will run, plus n words;
   what does not fit is counted only, so that the caller learns the size. */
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

/* rd = rn op rm */
static uint32_t e_alu(uint32_t op, bool x, unsigned rd, unsigned rn, unsigned rm) {
    return op | SF(x) | RM(rm) | RN(rn) | RD(rd);
}

static uint32_t e_mov(bool x, unsigned rd, unsigned rm) {
    return e_alu(OP_ORR, x, rd, REG_ZR, rm);
}

static uint32_t e_cmp(bool x, unsigned rn, unsigned rm) {
    return e_alu(OP_SUBS, x, REG_ZR, rn, rm);
}

/* rn's lowest byte (size 0) or halfword (1), extended to 32 bits */
static uint32_t e_ext(bool sign, unsigned size, unsigned rd, unsigned rn) {
    const uint32_t top_bit = (8u << size) - 1u;
    return (sign ? OP_SXT : OP_UXT) | top_bit << 10 | RN(rn) | RD(rd);
}

/* rd = value (16 bits) */
static uint32_t e_movz(bool x, unsigned rd, unsigned value) {
    return OP_MOVZ | SF(x) | value << 5 | RD(rd);
}

/* Two x registers to or from the stack, `at` bytes from sp; how: OP_PAIR_* bits. */
static uint32_t e_pair(uint32_t how, unsigned rt, unsigned rt2, int at) {
    return OP_STP_X | how | in_bits(at / 8, 7) << 15 | RT2(rt2) | RN(REG_SP) | RD(rt);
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

/* mrs of CNTPCT_EL0 or CNTVCT_EL0; one into xzr needs no scaling */
static bool is_tick_read(uint32_t i) {
    const uint32_t counter = i >> 5;
    return (counter == 0xD53BE020u >> 5 || counter == 0xD53BE040u >> 5) && field(i, 0, 5) != REG_ZR;
}

static void put(Asm *a, uint32_t w) {
    const size_t at = a->n++;
    if (at >= a->cap) {
        a->overflow = true;
        return;
    }
    a->out[at] = w;
}

/* Where the next instruction will run. */
static uint64_t pc(const Asm *a) {
    return a->base + 4u * (uint64_t)a->n;
}

/* Whether a branch with an offset field of `bits` + 1 bits, in words, gets there. */
static bool branch_ok(int64_t delta, unsigned bits) {
    const int64_t words = delta >> 2;
    return delta % 4 == 0 && words >> bits == words >> 63;
}

/* The word of a `b` over delta bytes, which branch_ok has checked. */
static uint32_t e_b(int64_t delta) {
    return OP_B | in_bits(delta >> 2, 26);
}

static bool put_b(Asm *a, uint64_t target) {
    const int64_t delta = (int64_t)(target - pc(a));
    const bool ok = branch_ok(delta, 25u);
    if (ok)
        put(a, e_b(delta));
    return ok;
}

/* To a place in the same stub, always near. */
static void put_cbnz_w(Asm *a, unsigned rt, uint64_t target) {
    const int64_t delta = (int64_t)(target - pc(a));
    put(a, OP_CBNZ_W | in_bits(delta >> 2, 19) << 5 | RD(rt));
}

/* Registers that a stub may use once it has saved them: `count` of x9 to x17 that
   are not in avoid (a bit each). False: there are not as many. */
static bool pick_scratch(unsigned *out, int count, uint32_t avoid) {
    for (unsigned r = 9u; count > 0; r++) {
        if (r > 17u)
            return false;
        if (avoid >> r & 1u)
            continue;
        *out++ = r;
        count--;
    }
    return true;
}

/* The scratch registers go to the stack in pairs, the odd one with xzr; the
   first pair moves the stack pointer. */
static int save_scratch(Asm *a, const unsigned *regs, int count) {
    const int frame = (count + 1) / 2 * 16;
    for (int k = 0; k < count; k += 2) {
        const unsigned second = k + 1 < count ? regs[k + 1] : REG_ZR;
        put(a, k == 0 ? e_pair(OP_PAIR_PRE, regs[0], second, -frame)
                      : e_pair(OP_PAIR_AT, regs[k], second, k * 8));
    }
    return frame;
}

/* And back, the first pair last, as it moves the stack pointer back. */
static void restore_scratch(Asm *a, const unsigned *regs, int count, int frame) {
    int k = count;
    if (k % 2 != 0) {
        k--;
        put(a, k == 0 ? OP_LDR_X_POST | in_bits(frame, 9) << 12 | RN(REG_SP) | RD(regs[0])
                      : OP_LDR_X | (uint32_t)k << 10 | RN(REG_SP) | RD(regs[k]));
    }
    while (k > 0) {
        k -= 2;
        put(a, k == 0 ? e_pair(OP_PAIR_LOAD | OP_PAIR_POST, regs[0], regs[1], frame)
                      : e_pair(OP_PAIR_LOAD | OP_PAIR_AT, regs[k], regs[k + 1], k * 8));
    }
}

/* A stub around an exclusive pair begins and ends alike: enter saves r and,
   as the stack pointer moved, puts what it was into addr if the site's address
   is sp; leave puts r back and branches to ret. */
static int enter(Asm *a, const unsigned *r, int count, bool on_sp, unsigned addr) {
    const int frame = save_scratch(a, r, count);
    if (on_sp)
        put(a, OP_ADD_IMM_X | (uint32_t)frame << 10 | RN(REG_SP) | RD(addr));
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
        a->out[at] = e_b((int64_t)words * 4);
    else
        a->out[at] = OP_BCOND | in_bits(words, 19) << 5 | cond;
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
    if (!pick_scratch(r, count, 1u << rs | 1u << rt | 1u << rn))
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
        put(a, OP_MRS_NZCV | RD(t_flags)); /* the compare below is not the game's */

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
        put(a, e_alu(OP_CSEL, sf, t_new, t_old, rs) | COND(cond[opc - 4u]));
    } else if (!swp) {
        put(a, e_alu(op[opc], sf, t_new, t_old, rs));
    }
    put(a, e_stxr(sz, rel, t_st, swp ? rs : t_new, t_addr));
    put_cbnz_w(a, t_st, again);

    if (rt != REG_ZR)
        put(a, e_mov(sf, rt, t_old));
    if (minmax)
        put(a, OP_MSR_NZCV | RD(t_flags));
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
    if (!pick_scratch(r, count, 1u << rs | 1u << rt | 1u << rn))
        return false;

    int idx = 0;
    unsigned t_old = r[idx++];
    unsigned t_st = r[idx++];
    unsigned t_flags = r[idx++];
    unsigned t_addr = (rn == REG_SP) ? r[idx++] : rn;
    unsigned t_cmp = narrow ? r[idx++] : rs;

    const int frame = enter(a, r, count, rn == REG_SP, t_addr);
    put(a, OP_MRS_NZCV | RD(t_flags));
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
    put(a, OP_MSR_NZCV | RD(t_flags));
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
    if (!pick_scratch(r, count, avoid))
        return false;

    int idx = 0;
    unsigned t_lo = r[idx++];
    unsigned t_hi = r[idx++];
    unsigned t_st = r[idx++];
    unsigned t_flags = r[idx++];
    unsigned t_addr = (rn == REG_SP) ? r[idx++] : rn;

    const int frame = enter(a, r, count, rn == REG_SP, t_addr);
    put(a, OP_MRS_NZCV | RD(t_flags));

    const uint64_t again = pc(a);
    put(a, e_ldxp(x, acq, t_lo, t_hi, t_addr));
    put(a, e_cmp(x, t_lo, rs));
    put(a, e_alu(OP_CCMP, x, 0u, t_hi, rs2) | COND(COND_EQ)); /* equal only if both halves are */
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
    put(a, OP_MSR_NZCV | RD(t_flags));
    return leave(a, r, count, frame, ret);
}

/* The counter in the ticks that the game expects: 31.25 MHz of them, not 19.2.
   One register is enough for the two factors; the stack moves by 16 all the same. */
static bool emit_tick(Asm *a, uint32_t i, uint64_t ret) {
    static const struct {
        uint32_t op;
        unsigned factor;
    } steps[] = {{OP_MUL_X, 625u}, {OP_UDIV_X, 384u}}; /* 31.25 / 19.2 */
    const unsigned rd = field(i, 0, 5);
    unsigned r[2];
    if (!pick_scratch(r, 2, 1u << rd))
        return false;
    put(a, i);
    const int frame = save_scratch(a, r, 2);
    for (size_t k = 0; k < O2N_ARRAY_SIZE(steps); k++) {
        put(a, e_movz(true, r[0], steps[k].factor));
        put(a, e_alu(steps[k].op, false, rd, rd, r[0]));
    }
    return leave(a, r, 2, frame, ret);
}

/* The gate's address, then a call of it with the SVC's number in w16. The call
   goes through x17: any call may change these two on its way. */
static bool emit_svc(Asm *a, uint32_t i, uint64_t ret, uint64_t gate) {
    static const unsigned frame_regs[2] = {29u, 30u};
    const uint64_t literal = pc(a);
    for (unsigned half = 0; half < 2u; half++)
        put(a, (uint32_t)(gate >> 32 * half));
    const int frame = save_scratch(a, frame_regs, 2);
    put(a, e_movz(false, 16u, field(i, 5, 16)));
    put(a, OP_LDR_X_LIT | in_bits((int64_t)(literal - pc(a)) / 4, 19) << 5 | RD(17u));
    put(a, OP_BLR | RN(17u));
    return leave(a, frame_regs, 2, frame, ret);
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

/* For the kinds that one word replaces: the same without pointer authentication,
   ldar for ldapr (stronger, and ARMv8.0 has it), nop for a hint. */
uint32_t o2n_rewrite_inplace(uint32_t i) {
    const uint32_t rn = RN(field(i, 5, 5));
    if ((i & 0xFFFFFBFFu) == 0xD65F0BFFu) /* retaa, retab */
        return A64_RET;
    if ((i & 0xFEDFF800u) == 0xD61F0800u) /* braa, blraa and their kin */
        return (field(i, 21, 1) ? OP_BLR : OP_BR) | rn;
    if (is_lse_amo(i))
        return 0x08DFFC00u | (i & 0xC0000000u) | rn | RD(field(i, 0, 5));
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
        t->text[k] = e_b(d);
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
