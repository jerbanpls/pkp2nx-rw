/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_ROMFS_EXPECT_H
#define O2N_ROMFS_EXPECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_ROMFS_EXPECT_SUFFIX ".o2n-expect"

int o2n_romfs_expect_parse(const char *text, size_t len, uint32_t *files, uint64_t *bytes);
int o2n_romfs_tally(const char *dir, uint32_t *files, uint64_t *bytes);
bool o2n_romfs_expect_check(const char *dir, char *msg, size_t msgsz);

#ifdef __cplusplus
}
#endif

#endif
