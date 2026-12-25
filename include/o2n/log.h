/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* The log: any thread adds lines to a ring without locking, one thread writes them out. */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* levels, as log_level names them */
enum {
    O2N_LOG_OFF = -1, /* nothing at all */
    O2N_LOG_ERROR, /* 0; what went wrong */
    O2N_LOG_INFO,  /* a normal run's story */
    O2N_LOG_DEBUG,
    O2N_LOG_TRACE
};

/* longest line, and longest split line */
#define O2N_LOG_LINE_MAX 240  /* with the end mark, as all sizes here */
#define O2N_LOG_LONG_MAX 1024

/* one macro per level */
#define O2N_ERR(...)       o2n_log(O2N_LOG_ERROR, __VA_ARGS__)
#define O2N_INFO(...)      o2n_log(O2N_LOG_INFO, __VA_ARGS__)
#define O2N_DEBUG(...)     o2n_log(O2N_LOG_DEBUG, __VA_ARGS__)
#define O2N_INFO_LONG(...) o2n_log_long(O2N_LOG_INFO, __VA_ARGS__) /* split when needed */

/* receives each line of a drain */
typedef void (*O2nLogSink)(void *ctx, const char *line, size_t len);

/* ---- level ---- */
void o2n_log_set_level(int level); /* later lines above it are not kept */
int o2n_log_get_level(void);
/* ---- writing ---- */
void o2n_log(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void o2n_log_long(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void o2n_log_raw(const char *text, size_t len); /* as it is, whatever the level */
/* ---- reading ---- */
/* One thread only. Hands each new line to sink, oldest first; returns how many. */
size_t o2n_log_drain(O2nLogSink sink, void *ctx);
uint64_t o2n_log_dropped(void); /* lines that were overwritten before a drain */
/* Copies the last n lines, oldest first, into rows of cols bytes; returns the rows filled. */
size_t o2n_log_recent(char *out, size_t cols, size_t n);
