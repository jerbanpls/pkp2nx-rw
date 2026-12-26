// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of upstream game-layer's HookSet (core/pkp_hook_set.h): the same adders over nxrt/hooks.h. Hooks are installed once at the
// game's start and stay (see nxrt/hooks.h), so the set only remembers its ids for remove(), in a fixed array (no heap).
#pragma once
#include <cstddef>
#include <cstdint>

#include "nxrt/hooks.h"

namespace nxrt::games::pkp {

class HookSet {
public:
    uint32_t add_inline(uint64_t addr, InlineHookFn fn, void* user = nullptr) { return keep(hook_add_inline(addr, fn, user)); }
    uint32_t add_mid(uint64_t addr, SiteHookFn fn, void* user = nullptr) { return keep(hook_add_mid(addr, fn, user)); }
    uint32_t add_entry(uint64_t addr, SiteHookFn fn, void* user = nullptr) { return keep(hook_add_entry(addr, fn, user)); }
    uint32_t add_call(uint64_t addr, SiteHookFn fn, void* user = nullptr) { return keep(hook_add_call(addr, fn, user)); }
    bool remove(uint32_t id) { return hook_remove(id); }
    void clear() {
        for (size_t i = 0; i < n_; ++i) hook_remove(ids_[i]);
        n_ = 0;
    }
    size_t size() const { return n_; }

private:
    uint32_t keep(uint32_t id) {
        if (id && n_ < kMax) ids_[n_++] = id;
        return id;
    }
    static constexpr size_t kMax = 32;
    uint32_t ids_[kMax] = {};
    size_t n_ = 0;
};

}  // namespace nxrt::games::pkp
