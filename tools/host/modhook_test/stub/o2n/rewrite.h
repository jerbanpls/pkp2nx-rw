/* Test stub of o2n/rewrite.h: only what o2n/modhook.h names. */
#pragma once
#include <stdint.h>
typedef struct O2nRewriteTarget { uint32_t *patch; uint64_t patch_cap, patch_used, patch_addr; } O2nRewriteTarget;
