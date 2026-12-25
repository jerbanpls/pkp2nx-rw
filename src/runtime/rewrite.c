/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/rewrite.h"
#include "o2n/util.h"

#define REG_ZR 31u
#define REG_SP 31u

#define COND_LO 0x3u
#define COND_HI 0x8u
#define COND_LT 0xBu
#define COND_GT 0xCu

/* Opcodes, all with their operands zero. Those of the first group are the 32-bit
   form: bit 31 (SF) makes them work on x registers. */
enum {
    OP_ADD = 0x0B000000,
    OP_BIC = 0x0A200000,
    OP_SUB_UXTB = 0x4B200000, /* rm's lowest byte; one more at bit 13: its lowest halfword */
    OP_ORR = 0x2A000000,
    OP_EOR = 0x4A000000,
    OP_SUBS = 0x6B000000,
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
#define OP_CBNZ_W 0x35000000u
#define OP_BR 0xD61F0000u
#define OP_BLR 0xD63F0000u
#define OP_RET 0xD65F0000u
#define OP_HINT 0xD503201Fu        /* hint 0: nop */
#define OP_EXCLUSIVE 0x08000000u   /* a store; with these: */
#define EXCL_LOAD (1u << 22)
#define EXCL_PAIR (1u << 21)
#define EXCL_ORDERED (1u << 15)    /* load-acquire, store-release */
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

/* A stub that is being written. The next instruction goes to `base`, where the stub
   will run, plus n words; what does not fit is counted only, so that the caller
   learns the size. */
typedef struct {
    uint32_t *out;
    size_t cap;
    size_t n;
    uint64_t base;
    bool failed;       /* it does not fit, or a branch cannot reach */
    uint32_t busy;     /* registers that are not to be used: a bit each */
    unsigned saved[9]; /* what is on the stack meanwhile */
    unsigned saved_count;
    struct {           /* the memory that an atomic instruction works on, and how */
        unsigned size; /* log2 of the bytes of one register */
        bool pair;     /* two registers */
        bool acquire, release;
        unsigned addr; /* the register with the address */
    } mem;
} Stub;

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

static void put(Stub *s, uint32_t word) {
    if (s->n < s->cap)
        s->out[s->n] = word;
    else
        s->failed = true;
    s->n++;
}

/* Where the next instruction will run. */
static uint64_t here(const Stub *s) {
    return s->base + s->n * sizeof(uint32_t);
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

/* Back to an earlier place in the same stub, always near. */
static void again_if_not_0(Stub *s, unsigned rt, uint64_t target) {
    const int64_t words = (int64_t)(target - here(s)) / 4;
    put(s, OP_CBNZ_W | in_bits(words, 19) << 5 | RD(rt));
}

/* A branch whose target comes later: it is written without its offset, and
   branch_here fills that in, to where the stub has got to. */
static size_t branch_ahead(Stub *s, uint32_t branch) {
    put(s, branch);
    return s->n - 1u;
}

static void branch_here(Stub *s, size_t at) {
    const uint32_t words = (uint32_t)(s->n - at);
    if (at < s->cap) /* a `b` has its offset at bit 0, the others at bit 5 */
        s->out[at] |= s->out[at] == OP_B ? words : words << 5;
}

/* A register for the stub's own use, x9 to x17, that nobody uses. The instruction
   names five at most, and a stub with that many needs four more: there are enough. */
static unsigned scratch(Stub *s) {
    unsigned r = 9u;
    while (r <= 17u && (s->busy >> r & 1u))
        r++;
    if (r > 17u) {
        s->failed = true;
        return REG_ZR;
    }
    s->busy |= 1u << r;
    s->saved[s->saved_count++] = r;
    return r;
}

/* Bytes that the saved registers take on the stack: they are there in pairs. */
static unsigned frame_bytes(const Stub *s) {
    return (s->saved_count + 1u) / 2u * 16u;
}

/* Saves them, an odd one with xzr; the first pair moves the stack pointer. */
static void save(Stub *s) {
    const unsigned *r = s->saved, count = s->saved_count;
    for (unsigned k = 0; k < count; k += 2u) {
        const unsigned second = k + 1u < count ? r[k + 1u] : REG_ZR;
        put(s, k == 0u ? e_pair(OP_PAIR_PRE, r[0], second, -(int)frame_bytes(s))
                       : e_pair(OP_PAIR_AT, r[k], second, (int)k * 8));
    }
}

/* Puts them back, the first pair last, as it moves the stack pointer back, and
   goes on behind the site. */
static void leave(Stub *s, uint64_t ret) {
    const unsigned *r = s->saved, frame = frame_bytes(s);
    unsigned k = s->saved_count;
    if (k % 2u != 0u) {
        k--;
        put(s, k == 0u ? OP_LDR_X_POST | in_bits(frame, 9) << 12 | RN(REG_SP) | RD(r[0])
                       : OP_LDR_X | k << 10 | RN(REG_SP) | RD(r[k]));
    }
    while (k > 0u) {
        k -= 2u;
        put(s, k == 0u ? e_pair(OP_PAIR_LOAD | OP_PAIR_POST, r[0], r[1], (int)frame)
                       : e_pair(OP_PAIR_LOAD | OP_PAIR_AT, r[k], r[k + 1u], (int)k * 8));
    }
    const int64_t delta = (int64_t)(ret - here(s));
    if (branch_ok(delta, 25u))
        put(s, e_b(delta));
    else
        s->failed = true;
}

/* The registers rs, rt and rn of any of them. */
#define NAMED(insn) (1u << field(insn, 16, 5) | 1u << field(insn, 0, 5) | 1u << field(insn, 5, 5))

/* A register for the address if that is in the stack pointer, which the stub moves. */
static void take_address(Stub *s, uint32_t insn) {
    const unsigned rn = field(insn, 5, 5);
    s->mem.addr = rn == REG_SP ? scratch(s) : rn;
}

/* Saves all registers that the stub has taken. */
static void enter(Stub *s, uint32_t insn) {
    save(s);
    if (field(insn, 5, 5) == REG_SP)
        put(s, OP_ADD_IMM_X | frame_bytes(s) << 10 | RN(REG_SP) | RD(s->mem.addr));
}

/* ldxr, ldaxr, stxr, stlxr and the same for pairs, of r and for a pair r2. */
static uint32_t exclusive(const Stub *s, bool ordered, unsigned r, unsigned r2) {
    return OP_EXCLUSIVE | s->mem.size << 30 | (s->mem.pair ? EXCL_PAIR : 0u) |
           (ordered ? EXCL_ORDERED : 0u) | RT2(s->mem.pair ? r2 : REG_ZR) | RN(s->mem.addr) | RD(r);
}

static void load_exclusive(Stub *s, unsigned r, unsigned r2) {
    put(s, exclusive(s, s->mem.acquire, r, r2) | EXCL_LOAD | RM(REG_ZR));
}

/* status: 0 if it was stored */
static void store_exclusive(Stub *s, unsigned status, unsigned r, unsigned r2) {
    put(s, exclusive(s, s->mem.release, r, r2) | RM(status));
}

/* ldadd and its kin, swp: load, work out the new value, store if nobody else did. */
static void emit_amo(Stub *s, uint32_t i, uint64_t ret) {
    /* new = old op rs; by the operation's number in the instruction */
    static const uint32_t ops[] = {
        OP_ADD, OP_BIC, OP_EOR, OP_ORR, /* ldadd, ldclr, ldeor, ldset */
        OP_CSEL | COND(COND_GT), OP_CSEL | COND(COND_LT), /* ldsmax, ldsmin */
        OP_CSEL | COND(COND_HI), OP_CSEL | COND(COND_LO), /* ldumax, ldumin */
    };
    const unsigned op = field(i, 12, 4), rs = field(i, 16, 5), rt = field(i, 0, 5);
    const bool swap = op >= O2N_ARRAY_SIZE(ops);
    const bool compares = !swap && op >= 4u, is_signed = op < 6u;
    const unsigned size = i >> 30;
    const bool wide = size == 3u;

    s->mem.size = size;
    s->mem.acquire = field(i, 23, 1);
    s->mem.release = field(i, 22, 1);
    s->busy = NAMED(i);
    /* The old value is loaded where it belongs, if the loop reads nothing else from
       there; if nobody wants it, the new one may take its place. */
    const bool in_place = rt != rs && rt != field(i, 5, 5) && rt != REG_ZR;
    const unsigned old = in_place ? rt : rt == REG_ZR && swap ? REG_ZR : scratch(s);
    const unsigned new = swap ? rs : rt == REG_ZR ? old : scratch(s);
    const unsigned status = scratch(s);
    take_address(s, i);
    const unsigned flags = compares ? scratch(s) : 0u;
    unsigned left = old, right = rs; /* what min and max compare */
    if (compares && size < 2u) {
        left = scratch(s);
        right = scratch(s);
    }

    enter(s, i);
    if (compares)
        put(s, OP_MRS_NZCV | RD(flags)); /* the compare below is not the game's */
    const uint64_t again = here(s);
    load_exclusive(s, old, REG_ZR);
    if (left != old) {
        put(s, is_signed ? e_ext(true, size, left, old) : e_mov(false, left, old));
        put(s, e_ext(is_signed, size, right, rs));
    }
    if (compares)
        put(s, e_cmp(wide, left, right));
    if (!swap)
        put(s, e_alu(ops[op], wide, new, old, rs));
    store_exclusive(s, status, new, REG_ZR);
    again_if_not_0(s, status, again);

    if (rt != REG_ZR && !in_place)
        put(s, e_mov(wide, rt, old));
    if (compares)
        put(s, OP_MSR_NZCV | RD(flags));
    leave(s, ret);
}

/* cas, and casp, which does the same with two registers at a time. They compare by
   a difference that is 0, so NZCV stays as it is and need not be saved. */
static void emit_cas(Stub *s, uint32_t i, uint64_t ret) {
    const unsigned rs = field(i, 16, 5), rt = field(i, 0, 5);
    const bool pair = !field(i, 23, 1);
    const unsigned size = i >> 30 | (pair ? 2u : 0u);
    const bool wide = size == 3u;

    s->mem.size = size;
    s->mem.pair = pair;
    s->mem.acquire = field(i, 22, 1);
    s->mem.release = field(i, 15, 1);
    s->busy = NAMED(i);
    if (pair) /* rs and rt are even */
        s->busy |= 2u << rs | 2u << rt;
    unsigned old[2] = {scratch(s), REG_ZR};
    if (pair)
        old[1] = scratch(s);
    const unsigned status = scratch(s), other_half = pair ? scratch(s) : REG_ZR;
    take_address(s, i);

    enter(s, i);
    const uint64_t again = here(s);
    load_exclusive(s, old[0], old[1]);
    if (size < 2u) /* the load has zero-extended, so must what it is compared with be */
        put(s, e_alu(OP_SUB_UXTB | size << 13, false, status, old[0], rs));
    else
        put(s, e_alu(OP_EOR, wide, status, old[0], rs));
    if (pair) {
        put(s, e_alu(OP_EOR, wide, other_half, old[1], rs + 1u));
        put(s, e_alu(OP_ORR, wide, status, status, other_half));
    }
    const size_t to_differs = branch_ahead(s, OP_CBNZ_W | SF(wide) | RD(status));
    store_exclusive(s, status, rt, rt + 1u);
    again_if_not_0(s, status, again);
    if (pair) { /* it was read as one only if a store of it succeeds: write it back */
        const size_t to_end = branch_ahead(s, OP_B);
        branch_here(s, to_differs);
        store_exclusive(s, status, old[0], old[1]);
        again_if_not_0(s, status, again);
        branch_here(s, to_end);
    } else { /* the load's exclusive access stays open, which does no harm: every store
                that is one begins with a load of its own */
        branch_here(s, to_differs);
    }
    if (rs != REG_ZR) /* never so for a pair */
        for (unsigned half = 0; half <= (unsigned)pair; half++)
            put(s, e_mov(wide, rs + half, old[half]));
    leave(s, ret);
}

/* The counter in the ticks that the game expects: 31.25 MHz of them, not 19.2.
   One register is enough for the two factors; the stack moves by 16 all the same. */
static void emit_tick(Stub *s, uint32_t i, uint64_t ret) {
    static const struct {
        uint32_t op;
        unsigned factor;
    } steps[] = {{OP_MUL_X, 625u}, {OP_UDIV_X, 384u}}; /* 31.25 / 19.2 */
    const unsigned rd = field(i, 0, 5);
    s->busy = 1u << rd;
    const unsigned factor = scratch(s);
    (void)scratch(s);
    put(s, i);
    save(s);
    for (size_t k = 0; k < O2N_ARRAY_SIZE(steps); k++) {
        put(s, e_movz(true, factor, steps[k].factor));
        put(s, e_alu(steps[k].op, false, rd, rd, factor));
    }
    leave(s, ret);
}

/* The gate's address, then a call of it with the SVC's number in w16. The call
   goes through x17: any call may change these two on its way. */
static void emit_svc(Stub *s, uint32_t i, uint64_t ret, uint64_t gate) {
    const uint64_t literal = here(s);
    for (unsigned half = 0; half < 2u; half++)
        put(s, (uint32_t)(gate >> 32 * half));
    s->saved[0] = 29u;
    s->saved[1] = 30u;
    s->saved_count = 2u;
    save(s);
    put(s, e_movz(false, 16u, field(i, 5, 16)));
    put(s, OP_LDR_X_LIT | in_bits((int64_t)(literal - here(s)) / 4, 19) << 5 | RD(17u));
    put(s, OP_BLR | RN(17u));
    leave(s, ret);
}

/* What the instructions are that this console lacks, or that are not to run as
   they are: a word that is `bits` where mask is set is of that kind. The first
   rule that fits counts, so an exception stands before its group. */
typedef struct {
    uint32_t mask, bits;
    int kind;
} Rule;

/* In groups, and k_group_of says by a word's highest byte which group can have a
   rule for it: a text has millions of words, and most need no look at the rules. */
static const Rule k_immediate[] = {
    {0x7FC0C000u, 0x51800000u, O2N_SITE_UNSUPPORTED}, /* subg */
};
static const Rule k_system[] = {
    {0xFFE0001Fu, 0xD4000001u, O2N_SITE_SVC},
    {0xFFFFFFFFu, 0xD50330FFu, O2N_SITE_NOP}, /* sb */
    /* mrs of CNTPCT_EL0 and CNTVCT_EL0; one into xzr needs no scaling */
    {0xFFFFFFFFu, 0xD53BE03Fu, O2N_SITE_NONE},
    {0xFFFFFFFFu, 0xD53BE05Fu, O2N_SITE_NONE},
    {0xFFFFFFE0u, 0xD53BE020u, O2N_SITE_TICK},
    {0xFFFFFFE0u, 0xD53BE040u, O2N_SITE_TICK},
};
static const Rule k_to_register[] = { /* with pointer authentication */
    {0xFFFFFBFFu, 0xD65F0BFFu, O2N_SITE_RET_PAC},     /* retaa, retab */
    {0xFEDFF800u, 0xD61F0800u, O2N_SITE_RET_PAC},     /* braa, blraa and their kin */
    {0xFFFFFBFFu, 0xD69F0BFFu, O2N_SITE_UNSUPPORTED}, /* eretaa, eretab */
};
static const Rule k_data[] = {
    {0xFFFFC000u, 0xDAC10000u, O2N_SITE_NOP},         /* pacia .. autdzb */
    {0xFFFFFBE0u, 0xDAC143E0u, O2N_SITE_NOP},         /* xpaci, xpacd */
    {0xFFE0FC00u, 0x9AC03000u, O2N_SITE_UNSUPPORTED}, /* pacga */
    {0xFFE0F800u, 0x9AC01000u, O2N_SITE_UNSUPPORTED}, /* irg, gmi */
};
static const Rule k_exclusive[] = {
    {0x3FA07C00u, 0x08A07C00u, O2N_SITE_LSE},         /* cas */
    {0xBFA17C00u, 0x08217C00u, O2N_SITE_UNSUPPORTED}, /* casp of an odd rs */
    {0xBFA07C01u, 0x08207C01u, O2N_SITE_UNSUPPORTED}, /* and of an odd rt */
    {0xBFA07C00u, 0x08207C00u, O2N_SITE_LSE},         /* casp */
};
static const Rule k_memory[] = {
    {0x3F208C00u, 0x38200000u, O2N_SITE_LSE},         /* ldadd .. ldumin */
    {0x3F20FC00u, 0x38208000u, O2N_SITE_LSE},         /* swp */
    {0x3FFFFC00u, 0x38BFC000u, O2N_SITE_RCPC},        /* ldapr */
    {0x3F200C00u, 0x38200000u, O2N_SITE_UNSUPPORTED}, /* the rest of that group */
    {0xFF200400u, 0xF8200400u, O2N_SITE_UNSUPPORTED}, /* ldraa, ldrab */
    {0xFFE00C00u, 0xD9200800u, O2N_SITE_NOP},         /* stg */
    {0xFF200000u, 0xD9200000u, O2N_SITE_UNSUPPORTED}, /* its kin */
    {0x3F200C00u, 0x19000000u, O2N_SITE_UNSUPPORTED}, /* ldapur, stlur */
};
enum { NO_RULES, IMMEDIATE, SYSTEM, TO_REGISTER, DATA, EXCLUSIVE, MEMORY };
#define RULES(list) {list, O2N_ARRAY_SIZE(list)}
static const struct {
    const Rule *rules;
    size_t count;
} k_groups[] = {
    [IMMEDIATE] = RULES(k_immediate), [SYSTEM] = RULES(k_system),
    [TO_REGISTER] = RULES(k_to_register), [DATA] = RULES(k_data),
    [EXCLUSIVE] = RULES(k_exclusive), [MEMORY] = RULES(k_memory),
};
static const uint8_t k_group_of[256] = {
    [0x51] = IMMEDIATE, [0xD1] = IMMEDIATE,
    [0xD4] = SYSTEM, [0xD5] = SYSTEM,
    [0xD6] = TO_REGISTER, [0xD7] = TO_REGISTER,
    [0x9A] = DATA, [0xDA] = DATA,
    [0x08] = EXCLUSIVE, [0x48] = EXCLUSIVE, [0x88] = EXCLUSIVE, [0xC8] = EXCLUSIVE,
    [0x38] = MEMORY, [0x78] = MEMORY, [0xB8] = MEMORY, [0xF8] = MEMORY, /* by size */
    [0x19] = MEMORY, [0x59] = MEMORY, [0x99] = MEMORY, [0xD9] = MEMORY,
};

int o2n_rewrite_classify(uint32_t insn, const O2nRewriteOptions *opt) {
    const unsigned group = k_group_of[insn >> 24];
    if (group == NO_RULES)
        return O2N_SITE_NONE;
    const Rule *rule = k_groups[group].rules, *const end = rule + k_groups[group].count;
    while (rule != end && (insn & rule->mask) != rule->bits)
        rule++;
    const int kind = rule != end ? rule->kind : O2N_SITE_NONE;
    if (kind == O2N_SITE_TICK && !(opt != NULL && opt->scale_ticks))
        return O2N_SITE_NONE;
    return kind;
}

/* For the kinds that one word replaces: the same without pointer authentication,
   ldar for ldapr (stronger, and ARMv8.0 has it), nop for a hint. */
uint32_t o2n_rewrite_inplace(uint32_t i) {
    const uint32_t rn = RN(field(i, 5, 5));
    if ((i & 0xFFFFFBFFu) == 0xD65F0BFFu) /* retaa, retab */
        return OP_RET | RN(30u);
    if ((i & 0xFEDFF800u) == 0xD61F0800u) /* braa, blraa and their kin */
        return (field(i, 21, 1) ? OP_BLR : OP_BR) | rn;
    if ((i & 0x3FFFFC00u) == 0x38BFC000u) /* ldapr */
        return 0x08DFFC00u | (i & 0xC0000000u) | rn | RD(field(i, 0, 5));
    return OP_HINT;
}

/* The most words that the stub of each kind can take. */
static const uint8_t k_stub_words[O2N_SITE_KINDS] = {
    [O2N_SITE_LSE] = 24, [O2N_SITE_SVC] = 10, [O2N_SITE_TICK] = 8,
};

size_t o2n_rewrite_stub_words(uint32_t insn, const O2nRewriteOptions *opt) {
    const int kind = o2n_rewrite_classify(insn, opt);
    return kind < 0 ? 0u : k_stub_words[kind];
}

long o2n_rewrite_emit(O2nStubRoom *room, uint32_t insn, uint64_t site_addr,
                      const O2nRewriteOptions *opt) {
    const int kind = o2n_rewrite_classify(insn, opt);
    const uint64_t ret = site_addr + 4u;
    Stub s = {.out = room->out, .cap = room->cap, .base = room->addr};
    size_t entry = 0;
    if (kind == O2N_SITE_LSE) {
        const bool cas = field(insn, 24, 6) == 0x08u; /* the group of the exclusives */
        (cas ? emit_cas : emit_amo)(&s, insn, ret);
    } else if (kind == O2N_SITE_TICK) {
        emit_tick(&s, insn, ret);
    } else if (kind == O2N_SITE_SVC) {
        /* Its first two words are data, on an 8-byte boundary; udf may stand before. */
        if (here(&s) % 8u != 0u)
            put(&s, 0u);
        entry = s.n + 2u;
        emit_svc(&s, insn, ret, opt != NULL ? opt->gate_entry : 0u);
    } else {
        s.failed = true;
    }
    room->used = s.n;
    return s.failed ? -1 : (long)entry;
}

void o2n_rewrite_scan(const uint32_t *text, size_t words,
                      const O2nRewriteOptions *opt, O2nRewriteStats *st) {
    *st = (O2nRewriteStats){0};
    for (const uint32_t *at = text; at != text + words; at++) {
        const int kind = o2n_rewrite_classify(*at, opt);
        if (kind >= 0) {
            st->sites[kind]++;
            st->patch_words += k_stub_words[kind];
        }
        if (kind == O2N_SITE_SVC) {
            const uint32_t number = field(*at, 5, 8);
            st->svc_seen[number / 8u] |= (uint8_t)(1u << number % 8u);
        } else if (kind == O2N_SITE_UNSUPPORTED && st->unsupported++ == 0u) {
            st->first_unsupported_insn = *at;
            st->first_unsupported_off = (uint32_t)((at - text) * 4);
        }
    }
}

/* Writes the stub for word k of the text behind the others, and the branch to it
   over that word. */
static bool divert(O2nRewriteTarget *t, const O2nRewriteOptions *opt, size_t k, char *err,
                   size_t errsz) {
    const uint64_t site = t->text_addr + 4u * (uint64_t)k;
    O2nStubRoom room = {.out = t->patch + t->patch_used,
                        .cap = t->patch_cap - t->patch_used,
                        .addr = t->patch_addr + 4u * (uint64_t)t->patch_used};
    const long entry = o2n_rewrite_emit(&room, t->text[k], site, opt);
    if (entry < 0) {
        o2n_snprintf(err, errsz, "cannot emit stub for %08x at text+0x%zx (%s)", t->text[k], k * 4u,
                     room.used > room.cap ? "patch area full" : "out of branch range");
        return false;
    }
    const int64_t delta = (int64_t)(room.addr + 4u * (uint64_t)entry - site);
    if (!branch_ok(delta, 25u)) {
        o2n_snprintf(err, errsz, "stub for text+0x%zx is out of branch range", k * 4u);
        return false;
    }
    t->text[k] = e_b(delta);
    t->patch_used += room.used;
    return true;
}

/* What there is to do with word k. False: err has the reason. */
static bool replace(O2nRewriteTarget *t, const O2nRewriteOptions *opt, size_t k, char *err,
                    size_t errsz) {
    uint32_t *const word = t->text + k;
    const int kind = o2n_rewrite_classify(*word, opt);
    if (kind < 0)
        return true;
    if (k_stub_words[kind] != 0u)
        return divert(t, opt, k, err, errsz);
    *word = o2n_rewrite_inplace(*word);
    return true;
}

int o2n_rewrite_apply(O2nRewriteTarget *t, const O2nRewriteOptions *opt,
                      O2nRewriteStats *st, char *err, size_t errsz) {
    const size_t before = t->patch_used;
    size_t k = 0;
    /* All of it is looked at first: a text that cannot be done stays as it is. */
    o2n_rewrite_scan(t->text, t->text_words, opt, st);
    if (st->unsupported != 0u) {
        o2n_snprintf(err, errsz, "%u unsupported instruction(s); first %08x at text+0x%x",
                     st->unsupported, st->first_unsupported_insn, st->first_unsupported_off);
        return -1;
    }
    while (k < t->text_words && replace(t, opt, k, err, errsz))
        k++;
    if (k < t->text_words)
        return -1;
    st->patch_words = t->patch_used - before;
    return 0;
}

const char *o2n_site_kind_name(int kind) {
    /* from the lowest number on, which is that of unsupported */
    static const char *const names[] = {
        "unsupported", "none", "ret_pac", "nop", "rcpc", "lse", "svc", "tick",
    };
    const unsigned at = (unsigned)(kind - O2N_SITE_UNSUPPORTED);
    return names[at < O2N_ARRAY_SIZE(names) ? at : 1u];
}
