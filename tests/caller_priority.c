/* caller_priority (gfx.c boost_caller, gate.c's table of own priorities) on a
   kernel as Horizon's: a thread runs at the higher of its own priority and the
   highest of the threads that wait for a mutex it holds; svcSetThreadPriority
   sets its own, svcGetThreadPriority reads the one it runs at. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef uint32_t Result;
#define R_FAILED(r) ((r) != 0)
#define R_SUCCEEDED(r) ((r) == 0)
#define CUR_THREAD_HANDLE 0xFFFF8000u
#define O2N_GATE_MAX_THREADS 128
static uint32_t told_lines;
#define O2N_INFO(...) (told_lines++, (void)snprintf(line, sizeof(line), __VA_ARGS__))
static char line[400];

static struct {
    int main_prio;
} g_o2n_gate = {44};

static s32 own = 56, waiter = 59; /* the calling thread's, and the highest waiter's */
static u64 self = 2448;
static void (*on_set)(void); /* runs inside svcSetThreadPriority, after it */
static Result svcGetThreadPriority(s32 *p, u32 h)
{
    (void)h;
    *p = own < waiter ? own : waiter;
    return 0;
}
static Result svcSetThreadPriority(u32 h, u32 p)
{
    (void)h;
    own = (s32)p;
    if (on_set) {
        void (*f)(void) = on_set;
        on_set = NULL;
        f();
    }
    return 0;
}
static Result svcGetThreadId(u64 *tid, u32 h)
{
    (void)h;
    *tid = self;
    return 0;
}

static uint32_t g_threads[O2N_GATE_MAX_THREADS];
static uint64_t g_thread_id[O2N_GATE_MAX_THREADS];
static int32_t g_thread_prio[O2N_GATE_MAX_THREADS];
#include "gate_own.inc"
#include "gfx_boost.inc"

static uint32_t failed;
#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            failed++;                                                                              \
            printf("line %d: %s (own %d)\n", __LINE__, #c, (int)own);                              \
        }                                                                                          \
    } while (0)

static void thread(uint64_t tid, s32 prio)
{
    self = tid;
    own = prio;
    waiter = 59;
    g_threads[7] = 0x1234;
    g_thread_prio[7] = prio;
    g_thread_id[7] = tid;
}

/* One wait for the service thread: who waits for the caller's mutex before it
   and from some moment of it. Returns the priority it waited at. */
static s32 call(s32 before, s32 during)
{
    waiter = before;
    int32_t b = boost_low();
    if (b < 0) {
        b = boost_caller();
    }
    waiter = during;
    s32 at = -1;
    svcGetThreadPriority(&at, CUR_THREAD_HANDLE);
    unboost_caller(b);
    waiter = 59;
    return at;
}

static void game_sets_50(void)
{
    g_thread_prio[7] = 50; /* gate.c, svc 0x0D: the table first, then the call */
    own = 50;
}

int main(void)
{
    /* current: what EVT131 to EVT167 did. The present thread (45) waits for
       the worker's mutex before the call: its priority stays. */
    g_own_prio = false;
    thread(2448, 56);
    call(45, 45);
    CHECK(own == 45);
    /* It begins to wait during the call: one step lost each time. */
    thread(2448, 56);
    for (int i = 0; i < 5; i++) {
        call(59, 45);
    }
    CHECK(own == 51);
    thread(2448, 56);
    call(59, 59);
    CHECK(own == 56);

    /* own: back at its own after each of them, waiting above the main thread. */
    g_own_prio = true;
    thread(2448, 56);
    CHECK(call(59, 59) == 43 && own == 56);
    CHECK(told_lines == 0);
    CHECK(call(45, 45) == 43 && own == 56);
    CHECK(told_lines == 1);
    for (int i = 0; i < 5; i++) {
        CHECK(call(59, 45) == 43 && own == 56);
    }
    /* The main and the present thread, and one above them. */
    thread(2427, 44);
    CHECK(boost_low() == -1 && own == 44);
    CHECK(call(59, 59) == 43 && own == 44);
    thread(2500, 45);
    CHECK(boost_low() == -1 && own == 45);
    CHECK(call(44, 44) == 43 && own == 45);
    thread(2500, 30);
    CHECK(call(59, 59) == 29 && own == 30);
    /* A thread the gate does not know (the runtime's own): one step up while it
       waits and back, as without the switch. */
    told_lines = 0;
    thread(2501, 24);
    g_thread_id[7] = 0;
    CHECK(boost_low() == -1 && own == 24);
    CHECK(call(59, 59) == 23 && own == 24);
    thread(2501, 56);
    g_thread_id[7] = 0;
    CHECK(call(59, 59) == 55 && own == 56);
    unboost_caller(-1);
    CHECK(own == 56);
    /* One the gate forgets during the wait (its handle was closed). */
    thread(2502, 56);
    int32_t f = boost_low();
    CHECK(f == 56 && own == 43);
    g_thread_id[7] = 0;
    unboost_caller(f);
    CHECK(own == 56 && told_lines == 0);
    /* The game sets its priority during the wait, or while it is put back. */
    thread(2448, 56);
    int32_t b = boost_low();
    game_sets_50();
    unboost_caller(b);
    CHECK(own == 50);
    thread(2448, 56);
    b = boost_low();
    on_set = game_sets_50;
    unboost_caller(b);
    CHECK(own == 50);
    /* Any order of waiters. */
    srand(168);
    for (int i = 0; i < 100000; i++) {
        s32 p = 44 + rand() % 14;
        thread(2448, p);
        for (int k = 0; k < 3; k++) {
            s32 w0 = 44 + rand() % 16, w1 = 44 + rand() % 16;
            s32 at = call(w0, w1);
            CHECK(at <= 43 && own == p);
        }
    }
    if (failed) {
        return 1;
    }
    puts("caller priority passed");
    return 0;
}
