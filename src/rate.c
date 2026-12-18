// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/rate.h>
#include <ucss/rate_fir.h>
#include <ucss/string.h>

#define RATE_NATIVE		32000
#define RATE_Q15_SHIFT		15

static s16 rate_sat(s64 acc)
{
	acc >>= RATE_Q15_SHIFT;

	if (acc > 32767)
		return 32767;
	if (acc < -32768)
		return -32768;

	return acc;
}

static void rate_hist_push(struct rate_conv *rc, s16 v)
{
	rc->idx = rc->idx ? rc->idx - 1 : RATE_HIST - 1;
	rc->hist[rc->idx] = v;
	rc->hist[rc->idx + RATE_HIST] = v;
}

/**
 * rate_conv_init() - set up a converter between 32000 Hz and another rate
 * @rc: converter state
 * @rate: stream rate: 32000, 16000 or 8000
 *
 * Return: 0 on success, -1 for an unsupported rate.
 */
int rate_conv_init(struct rate_conv *rc, u32 rate)
{
	memset(rc, 0, sizeof(*rc));

	switch (rate) {
	case RATE_NATIVE:
		rc->factor = 1;
		break;
	case RATE_NATIVE / 2:
		rc->factor = 2;
		rc->fir = rate_fir_16k;
		break;
	case RATE_NATIVE / 4:
		rc->factor = 4;
		rc->fir = rate_fir_8k;
		break;
	default:
		return -1;
	}

	rc->samples = RATE_TICK_SAMPLES / rc->factor;

	return 0;
}

/**
 * rate_conv_samples() - stream samples for each tick of RATE_TICK_SAMPLES
 * @rc: converter state
 *
 * Return: 4, 2 or 1.
 */
unsigned int rate_conv_samples(const struct rate_conv *rc)
{
	return rc->samples;
}

/**
 * rate_decimate() - low-pass filter and decimate a run of samples
 * @rc: converter state
 * @in: @count input samples, oldest first
 * @count: number of input samples
 * @out: takes @count divided by the factor of @rc output samples
 *
 * The filter cut-off is relative to the input rate, so a converter that
 * rate_conv_init() set up for 32000 to 16000 Hz also converts 16000 to
 * 8000 Hz.
 *
 * Return: the number of output samples.
 */
unsigned int rate_decimate(struct rate_conv *rc, const s16 *in,
			   unsigned int count, s16 *out)
{
	unsigned int i, t, n = 0;
	const short *fir = rc->fir;
	const s16 *x;
	s32 acc;

	if (rc->factor == 1) {
		memcpy(out, in, count * sizeof(*in));
		return count;
	}

	for (i = 0; i < count; i++) {
		rate_hist_push(rc, in[i]);
		if (++rc->phase < rc->factor)
			continue;

		rc->phase = 0;
		x = &rc->hist[rc->idx];
		acc = 0;
		for (t = 0; t < RATE_FIR_TAPS; t++)
			acc += (s32)fir[t] * x[t];
		out[n++] = rate_sat(acc);
	}

	return n;
}

/**
 * rate_down() - convert the 32 kHz samples of one tick to the stream rate
 * @rc: converter state
 * @in: RATE_TICK_SAMPLES samples at 32000 Hz, oldest first
 * @out: rate_conv_samples() output samples
 *
 * Return: the number of output samples.
 */
unsigned int rate_down(struct rate_conv *rc, const s16 *in, s16 *out)
{
	return rate_decimate(rc, in, RATE_TICK_SAMPLES, out);
}

/**
 * rate_interpolate() - insert samples and low-pass filter a run of samples
 * @rc: converter state
 * @in: @count input samples, oldest first
 * @count: number of input samples
 * @out: takes @count times the factor of @rc output samples
 *
 * Inserts zeros between the input samples and filters with the low-pass
 * filter scaled by the factor, one polyphase branch for each output. The
 * filter cut-off is relative to the output rate, so a converter that
 * rate_conv_init() set up for 16000 to 32000 Hz also converts 8000 to
 * 16000 Hz.
 */
void rate_interpolate(struct rate_conv *rc, const s16 *in, unsigned int count,
		      s16 *out)
{
	unsigned int i, p, t, k, n = 0, factor = rc->factor;
	const short *fir = rc->fir;
	const s16 *x;
	s32 acc;

	if (rc->factor == 1) {
		memcpy(out, in, count * sizeof(*in));
		return;
	}

	for (i = 0; i < count; i++) {
		rate_hist_push(rc, in[i]);
		x = &rc->hist[rc->idx];

		for (p = 0; p < factor; p++) {
			acc = 0;
			for (t = p, k = 0; t < RATE_FIR_TAPS; t += factor, k++)
				acc += (s32)fir[t] * x[k];
			out[n++] = rate_sat((s64)acc * factor);
		}
	}
}

/**
 * rate_up() - convert the stream samples of one tick to 32 kHz
 * @rc: converter state
 * @in: rate_conv_samples() samples at the stream rate, oldest first
 * @out: RATE_TICK_SAMPLES samples at 32000 Hz
 */
void rate_up(struct rate_conv *rc, const s16 *in, s16 *out)
{
	rate_interpolate(rc, in, rate_conv_samples(rc), out);
}
