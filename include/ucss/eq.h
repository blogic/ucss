/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_EQ_H
#define UCSS_EQ_H

#include <ucss/types.h>

#define EQ_TAPS			65
#define EQ_BLOCK_MAX		160

enum eq_type {
	EQ_NONE,
	EQ_SEND_HANDSET,
	EQ_SEND_HANDSFREE,
	EQ_EAR_HANDSET,
	EQ_EAR_HANDSET_SPEAKER,
	EQ_SPEAKER_HANDSFREE,
	EQ_TYPE_NUM,
};

struct eq {
	const short *fir;
	s16 hist[EQ_TAPS - 1 + EQ_BLOCK_MAX];
};

void eq_init(struct eq *eq, enum eq_type type);
void eq_run(struct eq *eq, s16 *samples, unsigned int count);

#endif
