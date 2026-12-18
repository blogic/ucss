// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/dsp.h>
#include <ucss/eq.h>
#include <ucss/eq_fir.h>
#include <ucss/string.h>

#define EQ_HIST			(EQ_TAPS - 1)

_Static_assert(EQ_TAPS == EQ_FIR_TAPS, "equaliser length");

static const short * const eq_firs[EQ_TYPE_NUM] = {
	[EQ_SEND_HANDSET] = eq_send_handset,
	[EQ_SEND_HANDSFREE] = eq_send_handsfree,
	[EQ_EAR_HANDSET] = eq_ear_handset,
	[EQ_EAR_HANDSET_SPEAKER] = eq_ear_handset_speaker,
	[EQ_SPEAKER_HANDSFREE] = eq_speaker_handsfree,
};

/**
 * eq_run() - filter a block of samples in place
 * @eq: equaliser state
 * @samples: @count samples at 16000 Hz
 * @count: number of samples, at most EQ_BLOCK_MAX
 *
 * An equaliser without a filter leaves the samples as they are.
 */
void eq_run(struct eq *eq, s16 *samples, unsigned int count)
{
	const short *fir = eq->fir;
	const s16 *x;
	unsigned int n, t;
	s32 acc;

	if (!fir)
		return;

	memcpy(&eq->hist[EQ_HIST], samples, count * sizeof(*samples));
	for (n = 0; n < count; n++) {
		x = &eq->hist[n];
		acc = 1 << (EQ_FIR_SHIFT - 1);
#pragma GCC unroll 4
		for (t = 0; t < EQ_TAPS; t++)
			acc += (s32)fir[t] * x[t];
		samples[n] = dsp_clamp(acc >> EQ_FIR_SHIFT, INT16_MIN, INT16_MAX);
	}
	memmove(eq->hist, &eq->hist[count], EQ_HIST * sizeof(eq->hist[0]));
}

/**
 * eq_init() - clear an equaliser and give it the filter of a type
 * @eq: equaliser state
 * @type: the equaliser of the processing chain; EQ_NONE for no filter
 */
void eq_init(struct eq *eq, enum eq_type type)
{
	memset(eq, 0, sizeof(*eq));
	eq->fir = eq_firs[type];
}
