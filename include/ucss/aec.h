/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_AEC_H
#define UCSS_AEC_H

#include <ucss/aec_post.h>
#include <ucss/types.h>

#define AEC_RATE		16000
#define AEC_TICK_SAMPLES	2

void aec_init(void);
void aec_reset(void);
void aec_restart(void);
void aec_adapt_set(bool on);
void aec_mode_set(enum aec_post_mode mode);
void aec_push(const s16 *mic, const s16 *ref);
void aec_pop(s16 *out);

#endif
