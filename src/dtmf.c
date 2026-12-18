// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/dtmf.h>
#include <ucss/string.h>
#include <ucss/tone_tables.h>

#define DTMF_BLOCK		204
#define DTMF_GROUP		4
#define DTMF_TONE_MIN		100
#define DTMF_POWER_MIN		((u64)(DTMF_TONE_MIN * DTMF_BLOCK / 2) * \
				 (DTMF_TONE_MIN * DTMF_BLOCK / 2))
#define DTMF_RATIO_NUM		63
#define DTMF_RATIO_DEN		10
#define DTMF_SHARE_PCT		55
#define DTMF_PCT		100
#define DTMF_START_BLOCKS	2
#define DTMF_END_BLOCKS		2
#define DTMF_MS_PER_S		1000

_Static_assert(ARRAY_SIZE(dtmf_coef) == DTMF_FREQS, "DTMF frequencies");

static const u8 dtmf_events[DTMF_GROUP][DTMF_GROUP] = {
	{ 1, 2, 3, 12 },
	{ 4, 5, 6, 13 },
	{ 7, 8, 9, 14 },
	{ 10, 0, 11, 15 },
};

static u64 filter_power(const struct dtmf_filter *f, s32 coef)
{
	s64 cross = (((s64)f->s1 * f->s2) >> DTMF_COEF_SHIFT) * coef;

	return (s64)f->s1 * f->s1 + (s64)f->s2 * f->s2 - cross;
}

static bool power_above(u64 big, u64 small)
{
	return big * DTMF_RATIO_DEN > small * DTMF_RATIO_NUM;
}

static int group_peak(const u64 *power)
{
	unsigned int i, peak = 0;

	for (i = 1; i < DTMF_GROUP; i++)
		if (power[i] > power[peak])
			peak = i;

	if (power[peak] < DTMF_POWER_MIN)
		return DTMF_NONE;

	for (i = 0; i < DTMF_GROUP; i++)
		if (i != peak && !power_above(power[peak], power[i]))
			return DTMF_NONE;

	return peak;
}

static int block_digit(struct dtmf *d)
{
	u64 power[DTMF_FREQS], pair;
	unsigned int i;
	int row, col;

	for (i = 0; i < DTMF_FREQS; i++)
		power[i] = filter_power(&d->filter[i], dtmf_coef[i]);

	row = group_peak(power);
	col = group_peak(power + DTMF_GROUP);
	if (row < 0 || col < 0)
		return DTMF_NONE;

	if (power_above(power[row], power[DTMF_GROUP + col]) ||
	    power_above(power[DTMF_GROUP + col], power[row]))
		return DTMF_NONE;

	pair = power[row] + power[DTMF_GROUP + col];
	if (pair * 2 * DTMF_PCT < d->energy * DTMF_BLOCK * DTMF_SHARE_PCT)
		return DTMF_NONE;

	return dtmf_events[row][col];
}

static void block_decide(struct dtmf *d, int cand, struct dtmf_result *result)
{
	d->hits = cand == DTMF_NONE ? 0 : cand == d->last ? d->hits + 1 : 1;
	d->last = cand;

	if (d->digit == DTMF_NONE) {
		if (d->hits < DTMF_START_BLOCKS)
			return;
		d->digit = cand;
		d->blocks = d->hits;
		d->misses = 0;
		result->change = DTMF_CHANGE_START;
		result->event = cand;
		return;
	}

	if (cand == d->digit) {
		d->blocks += 1 + d->misses;
		d->misses = 0;
		return;
	}

	if (++d->misses < DTMF_END_BLOCKS)
		return;

	result->change = DTMF_CHANGE_END;
	result->event = d->digit;
	result->duration_ms = d->blocks * DTMF_BLOCK * DTMF_MS_PER_S / DTMF_RATE;
	d->digit = DTMF_NONE;
}

/**
 * dtmf_init() - put a DTMF detector into its start state
 * @d: detector state
 */
void dtmf_init(struct dtmf *d)
{
	memset(d, 0, sizeof(*d));
	d->last = DTMF_NONE;
	d->digit = DTMF_NONE;
}

/**
 * dtmf_run() - feed samples to a DTMF detector up to the end of its block
 * @d: detector state
 * @samples: @count samples at DTMF_RATE
 * @count: number of samples
 * @result: takes the change that the end of a block gives; the event is the
 *	    RFC 4733 event code of the digit, the duration is valid for
 *	    DTMF_CHANGE_END
 *
 * Return: the number of samples taken. The caller calls again with the rest.
 */
unsigned int dtmf_run(struct dtmf *d, const s16 *samples, unsigned int count,
		      struct dtmf_result *result)
{
	struct dtmf_filter *f;
	unsigned int n, i;
	s32 s0;

	result->change = DTMF_CHANGE_NONE;
	if (count > DTMF_BLOCK - d->fill)
		count = DTMF_BLOCK - d->fill;

	for (n = 0; n < count; n++) {
		d->energy += (s32)samples[n] * samples[n];
		for (i = 0; i < DTMF_FREQS; i++) {
			f = &d->filter[i];
			s0 = samples[n] - f->s2 +
			     (s32)(((s64)f->s1 * dtmf_coef[i]) >> DTMF_COEF_SHIFT);
			f->s2 = f->s1;
			f->s1 = s0;
		}
	}

	d->fill += count;
	if (d->fill < DTMF_BLOCK)
		return count;

	block_decide(d, block_digit(d), result);
	memset(d->filter, 0, sizeof(d->filter));
	d->energy = 0;
	d->fill = 0;

	return count;
}
