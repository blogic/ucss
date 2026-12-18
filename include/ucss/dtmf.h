/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_DTMF_H
#define UCSS_DTMF_H

#include <ucss/types.h>

#define DTMF_RATE		16000
#define DTMF_FREQS		8
#define DTMF_NONE		(-1)

enum dtmf_change {
	DTMF_CHANGE_NONE,
	DTMF_CHANGE_START,
	DTMF_CHANGE_END,
};

struct dtmf_filter {
	s32 s1;
	s32 s2;
};

struct dtmf_result {
	enum dtmf_change change;
	u8 event;
	u16 duration_ms;
};

struct dtmf {
	struct dtmf_filter filter[DTMF_FREQS];
	u64 energy;
	unsigned int fill;
	int last;
	int digit;
	unsigned int hits;
	unsigned int misses;
	unsigned int blocks;
};

void dtmf_init(struct dtmf *d);
unsigned int dtmf_run(struct dtmf *d, const s16 *samples, unsigned int count,
		      struct dtmf_result *result);

#endif
