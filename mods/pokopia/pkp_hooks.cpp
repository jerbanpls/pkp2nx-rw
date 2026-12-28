// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: nxrt's hook API (nxrt/hooks.h) on the runtime's mod hooks. Ids are 1-based slots of a fixed table (no heap:
// handlers run on the game's threads).
#include <cstring>

#include "nxrt/host.h"
#include "nxrt/hooks.h"

namespace nxrt {
namespace {

enum class Kind : uint8_t { Entry, Mid, Call, Inline };

struct Slot {
    Kind kind;
    bool idle;
    SiteHookFn site;
    InlineHookFn inl;
    void* user;
    uint64_t addr;
    Slot* next;   // the next hook of the same place, or null
};

constexpr uint32_t kMax = O2N_MOD_HOOK_MAX;
Slot g_slots[kMax];
uint32_t g_n;

int run(Slot& s, O2nModCtx* c, uint64_t addr) {
    if (s.idle) return O2N_MOD_CONTINUE;
    if (s.kind == Kind::Inline) {
        s.inl(c, addr, s.user);
        return O2N_MOD_CONTINUE;
    }
    const int handled = s.site(c, addr, s.user);
    if (!handled) return O2N_MOD_CONTINUE;
    if (s.kind == Kind::Entry) return O2N_MOD_RETURN;   // at a function's first instruction: return to its caller with x0 / v0
    if (s.kind == Kind::Call) return O2N_MOD_SKIP;      // on a bl: the call is left out, x0 / v0 are its answer
    // Switch port: a midhook's "handled" (upstream game-layer: the rest of the function is done) has no native equivalent: mid-function, x30 and
    // sp are not the caller's, so a return from here would jump to a stale address. Go on with the function and say so once.
    static bool said;
    if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED) && g_host)
        g_host->log("mid hook at 0x%lx returned \"handled\": not supported natively, the function goes on", static_cast<unsigned long>(addr));
    return O2N_MOD_CONTINUE;
}

// The hooks of one place, in the order they were added, until one of them has done the function's work.
int trampoline(O2nModCtx* c, uint64_t addr, void* user) {
    for (Slot* s = static_cast<Slot*>(user); s; s = s->next)
        if (const int what = run(*s, c, addr); what != O2N_MOD_CONTINUE) return what;
    return O2N_MOD_CONTINUE;
}

// The last hook already at this place, or null. The code there is patched, so a second hook joins the first.
Slot* last_at(uint64_t addr) {
    for (uint32_t i = 0; i < g_n; ++i)
        if (g_slots[i].addr == addr && !g_slots[i].next) return &g_slots[i];
    return nullptr;
}

uint32_t add(Kind kind, uint64_t addr, SiteHookFn site, InlineHookFn inl, void* user) {
    if (!g_host || g_n >= kMax || (!site && !inl)) return 0;
    const uint64_t base = g_host->main_base;
    if (addr < base || addr - base >= g_host->main_text) {
        g_host->log("hook at 0x%lx: not in main's text", static_cast<unsigned long>(addr));
        return 0;
    }
    Slot& s = g_slots[g_n];
    s = Slot{kind, false, site, inl, user, addr, nullptr};
    if (Slot* const first = last_at(addr)) {
        first->next = &s;
        return ++g_n;
    }
    // Switch port: main is not mapped at its address yet while the hooks are installed: the runtime reads the word from its load image.
    const uint32_t word = g_host->main_word(static_cast<uint32_t>(addr - base));
    static const char* const kNames[] = {"entry hook", "mid hook", "call hook", "inline hook"};
    if (!g_host->hook(static_cast<uint32_t>(addr - base), word, &trampoline, &s, kNames[static_cast<int>(kind)])) {
        s = {};
        return 0;
    }
    return ++g_n;
}

}  // namespace

uint32_t hook_add_entry(uint64_t addr, SiteHookFn fn, void* user) { return add(Kind::Entry, addr, fn, nullptr, user); }
uint32_t hook_add_mid(uint64_t addr, SiteHookFn fn, void* user) { return add(Kind::Mid, addr, fn, nullptr, user); }
uint32_t hook_add_call(uint64_t addr, SiteHookFn fn, void* user) { return add(Kind::Call, addr, fn, nullptr, user); }
uint32_t hook_add_inline(uint64_t addr, InlineHookFn fn, void* user) { return add(Kind::Inline, addr, nullptr, fn, user); }

bool hook_remove(uint32_t id) {
    if (!id || id > g_n) return false;
    __atomic_store_n(&g_slots[id - 1].idle, true, __ATOMIC_RELEASE);
    return true;
}

}  // namespace nxrt
