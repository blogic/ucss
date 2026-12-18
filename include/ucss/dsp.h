/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_DSP_H
#define UCSS_DSP_H

#include <ucss/types.h>

#ifdef __arm__
static inline s32 dsp_smulwb(s32 a, s32 b)
{
	s32 r;

	asm("smulwb %0, %1, %2" : "=r" (r) : "r" (a), "r" (b));

	return r;
}

static inline s32 dsp_smlawb(s32 a, s32 b, s32 acc)
{
	s32 r;

	asm("smlawb %0, %1, %2, %3" : "=r" (r) : "r" (a), "r" (b), "r" (acc));

	return r;
}

static inline s32 dsp_qadd(s32 a, s32 b)
{
	s32 r;

	asm("qadd %0, %1, %2" : "=r" (r) : "r" (a), "r" (b));

	return r;
}
#else
static inline s32 dsp_smulwb(s32 a, s32 b)
{
	return (s32)(((s64)a * (s16)b) >> 16);
}

static inline s32 dsp_smlawb(s32 a, s32 b, s32 acc)
{
	return acc + dsp_smulwb(a, b);
}

static inline s32 dsp_qadd(s32 a, s32 b)
{
	s64 r = (s64)a + b;

	if (r > INT32_MAX)
		return INT32_MAX;
	if (r < INT32_MIN)
		return INT32_MIN;

	return r;
}
#endif

static inline s32 dsp_clamp(s32 v, s32 lo, s32 hi)
{
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;

	return v;
}

#endif
