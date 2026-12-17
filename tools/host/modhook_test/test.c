/* Emulated test of the mod hooks (o2n/modhook.h): the runtime's own encoder and dispatcher (gen_modhook.c, extracted
   verbatim) and its entry (src/runtime/modhook_asm.s) on stand-in game code (game.s), run by qemu-aarch64. Freestanding
   (no libc): exit status 0 when every check passes. */
#include "gen_modhook.c"

void *memcpy(void *d, const void *s, size_t n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { char *a = d; while (n--) *a++ = (char)c; return d; }

static long sys_write(const char *s, size_t n) {
    register long x0 __asm__("x0") = 1; register const char *x1 __asm__("x1") = s;
    register size_t x2 __asm__("x2") = n; register long x8 __asm__("x8") = 64;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x8) : "memory");
    return x0;
}
static void put(const char *s) { size_t n = 0; while (s[n]) n++; sys_write(s, n); }
static void put_hex(uint64_t v) { char b[19] = "0x"; for (int i = 0; i < 16; i++) b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15]; b[18] = 0; put(b); }

static int g_fail, g_checks;
static void check(int ok, const char *what) { g_checks++; if (!ok) { g_fail++; put("FAIL "); put(what); put("\n"); } }
static void check_eq(uint64_t got, uint64_t want, const char *what) {
    g_checks++;
    if (got != want) { g_fail++; put("FAIL "); put(what); put(": got "); put_hex(got); put(", want "); put_hex(want); put("\n"); }
}

extern uint32_t g_patch[];
extern uint64_t *g_out_ptr;
extern uint64_t g_data;
extern char g_blback_site[], g_bback[];
long g_blback(long);
long g_bback_fn(long) __asm__("g_bback");
extern char g_entry[], g_mid_site[], g_fmid[], g_skip[], g_b[], g_bl_site[], g_adrp[], g_chain[], g_preserve_site[];
long g_entry_fn(long, long) __asm__("g_entry");
long g_mid(long);
float g_fmid_fn(float, float) __asm__("g_fmid");
long g_skip_fn(long) __asm__("g_skip");
long g_b_fn(long) __asm__("g_b");
long g_bl(long);
long g_adrp_fn(void) __asm__("g_adrp");
long g_chain_fn(long) __asm__("g_chain");
long g_plain(long, long);
void g_preserve(void);
void pkp_native_call(O2nModCtx *c, uint64_t fn, uint64_t sp);

static uint32_t g_used;

/* As modhook.c's host_hook: word check, veneer, branch at the site. */
static int install(void *site, O2nModHandler fn, void *user) {
    uint32_t word = *(volatile uint32_t *)site, at;
    g_used = (g_used + 1) & ~1u;
    uint32_t *ven = g_patch + g_used;
    if (!o2n_mod_encode((uint64_t)site, word, (uint64_t)ven, g_nmods, (uint64_t)o2n_mod_entry, ven, &at)) return 0;
    g_mods[g_nmods] = (ModHook){fn, user, (uint64_t)site};
    g_nmods++;
    g_used += O2N_MOD_VENEER_WORDS;
    *(volatile uint32_t *)site = at;
    return 1;
}

static int g_hits[16];
static uint64_t g_seen[16];

static int h_entry_return(O2nModCtx *c, uint64_t a, void *u) { (void)a; (void)u; g_hits[0]++; g_seen[0] = c->x[31];
    if (c->x[0] == 1000) { c->x[0] = 99; return O2N_MOD_RETURN; } return O2N_MOD_CONTINUE; }
static int h_mid(O2nModCtx *c, uint64_t a, void *u) { (void)a; (void)u; g_hits[1]++; g_seen[1] = c->x[19];
    if (c->x[0] == 50) c->x[19] = 7; return O2N_MOD_CONTINUE; }
static int h_fmid(O2nModCtx *c, uint64_t a, void *u) { (void)a; (void)u; g_hits[2]++; c->v[1].f[0] = 10.0f; return O2N_MOD_CONTINUE; }
static int h_skip(O2nModCtx *c, uint64_t a, void *u) { (void)a; (void)u; g_hits[3]++; return c->x[0] == 7 ? O2N_MOD_SKIP : O2N_MOD_CONTINUE; }
static int h_count(O2nModCtx *c, uint64_t a, void *u) { (void)c; (void)a; g_hits[(int)(uintptr_t)u]++; return O2N_MOD_CONTINUE; }
static int g_order[4], g_norder;
static int h_chain_a(O2nModCtx *c, uint64_t a, void *u) { (void)a; (void)u; g_order[g_norder++] = 1; c->x[0] += 100; return O2N_MOD_CONTINUE; }
static int h_chain_b(O2nModCtx *c, uint64_t a, void *u) { (void)a; (void)u; g_order[g_norder++] = 2; c->x[0] *= 2; return O2N_MOD_CONTINUE; }
static int h_nothing(O2nModCtx *c, uint64_t a, void *u) { (void)a; (void)u; memcpy(&g_seen[8], c, 0); g_hits[8]++; return O2N_MOD_CONTINUE; }
static uint8_t g_scratch[0x4000] __attribute__((aligned(16)));
static int h_callback(O2nModCtx *c, uint64_t a, void *u) {
    (void)a; (void)u; g_hits[9]++;
    if (c->x[0] == 1000) return O2N_MOD_CONTINUE;   /* leave the RETURN case to the hook below */
    O2nModCtx call = *c;
    call.x[0] = 30; call.x[1] = 12;
    uint64_t top = (uint64_t)(g_scratch + sizeof g_scratch);
    pkp_native_call(&call, (uint64_t)g_plain, top);
    g_seen[9] = call.x[0]; g_seen[10] = call.x[1]; g_seen[11] = top;
    c->x[0] += call.x[0];   /* the game's a + 42 */
    return O2N_MOD_CONTINUE;
}

int test_main(uint64_t sp0) {
    (void)sp0;
    /* entry hook: CONTINUE runs the moved first instruction; RETURN gives x0 to the caller with the caller's sp */
    check(install(g_entry, h_entry_return, 0), "install entry");
    check_eq((uint64_t)g_entry_fn(2, 3), 5, "entry CONTINUE result");
    uint64_t here; __asm__ volatile("mov %0, sp" : "=r"(here));
    check_eq((uint64_t)g_entry_fn(1000, 1), 99, "entry RETURN result");
    uint64_t after; __asm__ volatile("mov %0, sp" : "=r"(after));
    check_eq(after, here, "sp after RETURN");
    check_eq(g_seen[0], here, "ctx sp is the game's sp at the call");
    check_eq((uint64_t)g_hits[0], 2, "entry hits");
    /* mid hook: a changed register reaches the game */
    check(install(g_mid_site, h_mid, 0), "install mid");
    check_eq((uint64_t)g_mid(1), 6, "mid unchanged");
    check_eq(g_seen[1], 5, "mid sees x19");
    check_eq((uint64_t)g_mid(50), 57, "mid changed x19");
    /* vector registers */
    check(install(g_fmid, h_fmid, 0), "install fmid");
    float f = g_fmid_fn(1.5f, 2.0f);
    check(f == 11.5f, "mid changed s1");
    /* SKIP */
    check(install(g_skip, h_skip, 0), "install skip");
    check_eq((uint64_t)g_skip_fn(1), 12, "skip CONTINUE");
    check_eq((uint64_t)g_skip_fn(7), 17, "skip SKIP");
    /* moved b, bl and adrp */
    check(install(g_b, h_count, (void *)4), "install b");
    check_eq((uint64_t)g_b_fn(1), 3, "moved b");
    check(install(g_bl_site, h_count, (void *)5), "install bl");
    check_eq((uint64_t)g_bl(4), 13, "moved bl");
    check(install(g_adrp, h_count, (void *)6), "install adrp");
    check_eq((uint64_t)g_adrp_fn(), 0x5eed, "moved adrp");
    check_eq((uint64_t)(g_hits[4] + g_hits[5] + g_hits[6]), 3, "b/bl/adrp hits");
    /* backward bl and b (negative offsets) */
    check(install(g_blback_site, h_count, (void *)7), "install backward bl");
    check_eq((uint64_t)g_blback(1), 7, "moved backward bl");
    check(install(g_bback, h_count, (void *)7), "install backward b");
    check_eq((uint64_t)g_bback_fn(1), 6, "moved backward b");
    check_eq((uint64_t)g_hits[7], 2, "backward hits");
    /* two hooks on one site: the second installed runs first */
    check(install(g_chain, h_chain_a, 0), "install chain a");
    check(install(g_chain, h_chain_b, 0), "install chain b");
    check_eq((uint64_t)g_chain_fn(1), (1 * 2 + 100) + 1, "chain result");
    check(g_norder == 2 && g_order[0] == 2 && g_order[1] == 1, "chain order");
    /* every register kept when the handler changes nothing */
    static uint64_t want[0x310 / 8], got[0x310 / 8];
    g_out_ptr = want;
    g_preserve();
    check(install(g_preserve_site, h_nothing, 0), "install preserve");
    g_out_ptr = got;
    g_preserve();
    check_eq((uint64_t)g_hits[8], 1, "preserve hit");
    for (int i = 0; i < 0x310 / 8; i++) {
        if (i == 33) continue;   /* pad */
        if (want[i] != got[i]) { put("register slot "); put_hex((uint64_t)i); put(" "); }
        check_eq(got[i], want[i], "register kept");
    }
    check_eq(want[32] & 0xf0000000u, 0xa0000000u, "nzcv set by the test");
    /* a handler that calls game code on a scratch stack */
    static uint32_t fn2[8] __attribute__((aligned(8)));
    (void)fn2;
    check(install(g_entry, h_callback, 0), "install callback (chained on entry)");
    check_eq((uint64_t)g_entry_fn(1, 1), 2 + 42, "callback result");
    check_eq(g_seen[9], 42, "native call result");
    check_eq(g_seen[10], g_seen[11], "native call ran on the scratch stack");
    check_eq((uint64_t)g_entry_fn(1000, 1), 99, "RETURN through a chain");

    put(g_fail ? "modhook test: FAILED " : "modhook test: all ");
    put_hex((uint64_t)g_checks); put(" checks, "); put_hex((uint64_t)g_fail); put(" failed\n");
    return g_fail ? 1 : 0;
}
