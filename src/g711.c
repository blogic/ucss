// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/g711.h>

#define ULAW_BIAS		0x84
#define ULAW_CLIP		32635
#define ULAW_SIGN		0x80
#define ULAW_SEG_SHIFT		4
#define ULAW_SEG_MASK		0x07
#define ULAW_MANT_MASK		0x0f
#define ULAW_TOP_BIT		0x4000
#define ULAW_SEG_MAX		7

#define ALAW_XOR		0x55
#define ALAW_SIGN		0x80
#define ALAW_SEG_SHIFT		4
#define ALAW_SEG_MASK		0x70
#define ALAW_MANT_MASK		0x0f
#define ALAW_SEGS		8
#define ALAW_SEG0_END		0x1f
#define ALAW_PCM_SHIFT		3
#define ALAW_STEP_HALF		8
#define ALAW_SEG_BASE		0x108

/**
 * g711_ulaw_decode() - expand one mu-law byte
 * @code: G.711 mu-law code
 *
 * Return: the linear sample.
 */
s16 g711_ulaw_decode(u8 code)
{
	s32 mag;

	code = ~code;
	mag = ((code & ULAW_MANT_MASK) << 3) + ULAW_BIAS;
	mag <<= (code >> ULAW_SEG_SHIFT) & ULAW_SEG_MASK;

	return code & ULAW_SIGN ? ULAW_BIAS - mag : mag - ULAW_BIAS;
}

/**
 * g711_ulaw_encode() - compress one linear sample to mu-law
 * @sample: linear sample
 *
 * Return: the G.711 mu-law code.
 */
u8 g711_ulaw_encode(s16 sample)
{
	s32 mag = sample;
	u32 seg = ULAW_SEG_MAX, mask = ULAW_TOP_BIT;
	u8 sign = 0;

	if (mag < 0) {
		mag = ~mag;
		sign = ULAW_SIGN;
	}
	if (mag > ULAW_CLIP)
		mag = ULAW_CLIP;
	mag += ULAW_BIAS;

	for (; seg && !(mag & mask); seg--)
		mask >>= 1;

	return ~(sign | seg << ULAW_SEG_SHIFT |
		 ((mag >> (seg + 3)) & ULAW_MANT_MASK));
}

/**
 * g711_alaw_decode() - expand one A-law byte
 * @code: G.711 A-law code
 *
 * Return: the linear sample.
 */
s16 g711_alaw_decode(u8 code)
{
	u32 seg;
	s32 mag;

	code ^= ALAW_XOR;
	mag = (code & ALAW_MANT_MASK) << 4;
	seg = (code & ALAW_SEG_MASK) >> ALAW_SEG_SHIFT;
	if (seg == 0)
		mag += ALAW_STEP_HALF;
	else
		mag = (mag + ALAW_SEG_BASE) << (seg - 1);

	return code & ALAW_SIGN ? mag : -mag;
}

/**
 * g711_alaw_encode() - compress one linear sample to A-law
 * @sample: linear sample
 *
 * Return: the G.711 A-law code.
 */
u8 g711_alaw_encode(s16 sample)
{
	s32 pcm = sample;
	u32 seg, end = ALAW_SEG0_END;
	u8 mask = ALAW_XOR | ALAW_SIGN, code;

	if (pcm < 0) {
		pcm = -pcm - 1;
		mask = ALAW_XOR;
	}
	pcm >>= ALAW_PCM_SHIFT;

	for (seg = 0; seg < ALAW_SEGS && pcm > (s32)end; seg++)
		end = (end << 1) | 1;
	if (seg == ALAW_SEGS)
		return 0x7f ^ mask;

	code = seg << ALAW_SEG_SHIFT;
	code |= (seg < 2 ? pcm >> 1 : pcm >> seg) & ALAW_MANT_MASK;

	return code ^ mask;
}
