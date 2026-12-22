/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef enum {
    O2N_LOG_OFF   = -1,
    O2N_LOG_ERROR = 0,
    O2N_LOG_INFO  = 1,
    O2N_LOG_DEBUG = 2,
    O2N_LOG_TRACE = 3,
} O2nLogLevel;

#define O2N_LOG_LINE_MAX 240
#define O2N_LOG_LONG_MAX 1024

#define O2N_ERR(...)       o2n_log(O2N_LOG_ERROR, __VA_ARGS__)
#define O2N_INFO(...)      o2n_log(O2N_LOG_INFO, __VA_ARGS__)
#define O2N_INFO_LONG(...) o2n_log_long(O2N_LOG_INFO, __VA_ARGS__)
#define O2N_DEBUG(...)     o2n_log(O2N_LOG_DEBUG, __VA_ARGS__)
#define O2N_TRACE(...)     o2n_log(O2N_LOG_TRACE, __VA_ARGS__)

typedef void (*O2nLogSink)(void *ctx, const char *line, size_t len);

void o2n_log_set_level(int level);
int o2n_log_get_level(void);
void o2n_log(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void o2n_log_long(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void o2n_log_raw(const char *text, size_t len);
size_t o2n_log_drain(O2nLogSink sink, void *ctx);
size_t o2n_log_recent(char *out, size_t cols, size_t n);
uint64_t o2n_log_dropped(void);
