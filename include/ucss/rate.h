/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_RATE_H
#define UCSS_RATE_H

#include <ucss/types.h>

#define RATE_TICK_SAMPLES	4
#define RATE_HIST		48

struct rate_conv {
	const short *fir;
	unsigned int factor;
	unsigned int samples;
	unsigned int phase;
	unsigned int idx;
	s16 hist[2 * RATE_HIST];
};

int rate_conv_init(struct rate_conv *rc, u32 rate);
unsigned int rate_conv_samples(const struct rate_conv *rc);
unsigned int rate_decimate(struct rate_conv *rc, const s16 *in,
			   unsigned int count, s16 *out);
unsigned int rate_down(struct rate_conv *rc, const s16 *in, s16 *out);
void rate_interpolate(struct rate_conv *rc, const s16 *in, unsigned int count,
		      s16 *out);
void rate_up(struct rate_conv *rc, const s16 *in, s16 *out);

#endif
