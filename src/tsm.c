// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/dsp.h>
#include <ucss/string.h>
#include <ucss/tsm.h>

#define TSM_SIGMA		24
#define TSM_GAP_MAX		65535
#define TSM_GAP_MIN		(15 * TSM_RATE_FACTOR)
#define TSM_INSERT_END		(40 * TSM_RATE_FACTOR)
#define TSM_SILENCE_HOP		(80 * TSM_RATE_FACTOR)
#define TSM_SILENCE_SAMPLES	40
#define TSM_SILENCE_ENERGY	2048
#define TSM_LAG_MIN		(15 * TSM_RATE_FACTOR)
#define TSM_LAG_MAX		(120 * TSM_RATE_FACTOR)
#define TSM_LAG_STEP		(2 * TSM_RATE_FACTOR)
#define TSM_LAG_COUNT		53
#define TSM_LAG_DEFAULT		(40 * TSM_RATE_FACTOR)
#define TSM_COARSE_TERMS	(60 * TSM_RATE_FACTOR)
#define TSM_WEIGHT_FULL		150
#define TSM_WEIGHT_KNEE		29
#define TSM_INSERT_SPAN		(80 * TSM_RATE_FACTOR)
#define TSM_FADE_STEPS		21
#define TSM_TRY_REJECT		1
#define TSM_TRY_MID		2
#define TSM_RATIO_GOOD		2.828427f
#define TSM_RATIO_MID		11.313708f
#define TSM_RHO2_GOOD		0.353553f
#define TSM_RHO2_MID		0.088388f

enum tsm_quality {
	TSM_QUALITY_GOOD,
	TSM_QUALITY_MID,
	TSM_QUALITY_BAD,
};

static s16 *tsm_point(struct tsm *t)
{
	return &t->x[TSM_HISTORY];
}

static void tsm_consume(struct tsm *t, unsigned int n)
{
	memmove(t->x, &t->x[n], (TSM_HISTORY + t->look - n) * sizeof(t->x[0]));
	t->look -= n;
}

static void tsm_emit(struct tsm *t, const s16 *src, unsigned int n)
{
	memcpy(&t->out[t->out_len], src, n * sizeof(*src));
	t->out_len += n;
}

static void tsm_copy(struct tsm *t, unsigned int n)
{
	tsm_emit(t, tsm_point(t), n);
	tsm_consume(t, n);
}

static s16 tsm_fade(s32 in, s32 out, unsigned int i)
{
	return (in * (s32)(i + 1) + out * (s32)(TSM_FADE - i)) / TSM_FADE_STEPS;
}

static void tsm_remove_start(struct tsm *t)
{
	unsigned int n = t->hop < TSM_FADE ? t->hop : TSM_FADE;

	memcpy(t->fade_out, tsm_point(t), n * sizeof(t->fade_out[0]));
	tsm_consume(t, t->hop);
	t->stats.removed += t->hop;
	t->step = TSM_STEP_REMOVE_FADE;
}

static void tsm_remove_fade(struct tsm *t)
{
	s16 *x = tsm_point(t);
	s16 z[TSM_FADE];
	unsigned int i;

	for (i = 0; i < TSM_FADE; i++)
		z[i] = tsm_fade(x[i], i < t->hop ? t->fade_out[i] : z[i - t->hop], i);
	memcpy(x, z, sizeof(z));

	tsm_copy(t, t->hop);
	t->step = TSM_STEP_DECIDE;
}

static void tsm_insert_start(struct tsm *t)
{
	s16 *x = tsm_point(t);
	s16 seg[TSM_LAG_MAX];
	unsigned int i, n = t->hop > TSM_FADE ? t->hop : TSM_FADE;

	for (i = 0; i < n; i++)
		seg[i] = i < TSM_FADE ? tsm_fade(x[(int)i - (int)t->hop], x[i], i) :
					x[(int)i - (int)t->hop];

	tsm_emit(t, seg, t->hop);
	if (t->hop < TSM_FADE)
		memcpy(x, &seg[t->hop], (TSM_FADE - t->hop) * sizeof(seg[0]));
	t->stats.inserted += t->hop;
	t->step = TSM_STEP_INSERT_COPY;
}

static void tsm_change(struct tsm *t, unsigned int hop)
{
	t->hop = hop;
	t->tokens -= hop;
	t->gap -= hop;
	t->stats.operations++;
	if (t->gap <= (t->insert ? TSM_INSERT_END : 0))
		t->open = false;

	if (t->insert)
		tsm_insert_start(t);
	else
		tsm_remove_start(t);
}

static bool tsm_silent(struct tsm *t)
{
	const s16 *x = tsm_point(t);
	u32 first = 0, second = 0;
	unsigned int j;

	for (j = 0; j < TSM_SILENCE_SAMPLES; j++) {
		first += (s32)x[TSM_RATE_FACTOR * j] * x[TSM_RATE_FACTOR * j];
		second += (s32)x[TSM_SILENCE_HOP / 2 + TSM_RATE_FACTOR * j] *
			  x[TSM_SILENCE_HOP / 2 + TSM_RATE_FACTOR * j];
		if (first >= TSM_SILENCE_ENERGY || second >= TSM_SILENCE_ENERGY)
			return false;
	}

	return true;
}

static s64 tsm_correlate(const s16 *x, unsigned int lag, unsigned int terms)
{
	const s16 *past = x - lag;
	s64 sum = 0;
	unsigned int k;

	for (k = 0; k < terms; k++)
		sum += (s32)x[2 * k] * past[2 * k];

	return sum;
}

static unsigned int tsm_coarse(const s16 *x)
{
	unsigned int j, lag, best = 0;
	s64 score, top = 0;

	for (j = 0; j < TSM_LAG_COUNT; j++) {
		lag = TSM_LAG_MIN + TSM_LAG_STEP * j;
		score = tsm_correlate(x, lag, TSM_COARSE_TERMS) *
			(TSM_WEIGHT_FULL - (j > TSM_WEIGHT_KNEE ? j - TSM_WEIGHT_KNEE : 0));
		if (score > top) {
			top = score;
			best = lag;
		}
	}

	return best;
}

static unsigned int tsm_climb(const s16 *x, unsigned int start, int dir,
			      unsigned int terms, s64 *best)
{
	unsigned int lag = start;
	s64 c;

	while (lag + dir >= TSM_LAG_MIN && lag + dir <= TSM_LAG_MAX) {
		c = tsm_correlate(x, lag + dir, terms);
		if (c <= *best)
			break;
		*best = c;
		lag += dir;
	}

	return lag;
}

static unsigned int tsm_search(struct tsm *t, s64 *best)
{
	const s16 *x = tsm_point(t);
	unsigned int coarse = tsm_coarse(x), lag;

	if (!coarse) {
		*best = 0;
		return TSM_LAG_DEFAULT;
	}

	*best = tsm_correlate(x, coarse, coarse / 2);
	lag = tsm_climb(x, coarse, 1, coarse / 2, best);
	if (lag == coarse)
		lag = tsm_climb(x, coarse, -1, coarse / 2, best);

	return lag;
}

static enum tsm_quality tsm_quality(struct tsm *t, unsigned int lag, s64 best)
{
	const s16 *x = tsm_point(t);
	unsigned int span = t->insert && lag > TSM_INSERT_SPAN ? TSM_INSERT_SPAN : lag;
	unsigned int k, terms = span / TSM_RATE_FACTOR * TSM_RATE_FACTOR / 2;
	float before = 1.0f, after = 1.0f, corr;

	for (k = 0; k < terms; k++) {
		before += (float)((s32)x[(int)(2 * k) - (int)span] * x[(int)(2 * k) - (int)span]);
		after += (float)((s32)x[2 * k] * x[2 * k]);
	}

	if (after >= before) {
		if (after <= TSM_RATIO_GOOD * before)
			return TSM_QUALITY_GOOD;
		return after <= TSM_RATIO_MID * before ? TSM_QUALITY_MID :
							 TSM_QUALITY_BAD;
	}
	if (best <= 0)
		return TSM_QUALITY_BAD;

	corr = (float)best;
	if (corr * corr >= TSM_RHO2_GOOD * before * after)
		return TSM_QUALITY_GOOD;

	return corr * corr >= TSM_RHO2_MID * before * after ? TSM_QUALITY_MID :
							      TSM_QUALITY_BAD;
}

static bool tsm_accept(struct tsm *t, enum tsm_quality quality)
{
	if (quality == TSM_QUALITY_GOOD)
		return true;

	t->tries++;
	if (t->tries == TSM_TRY_REJECT)
		return false;
	if (t->tries == TSM_TRY_MID)
		return quality == TSM_QUALITY_MID;

	return true;
}

static void tsm_decide(struct tsm *t)
{
	unsigned int lag;
	s64 best;

	if (!t->open) {
		tsm_copy(t, t->hop);
		return;
	}
	if (tsm_silent(t)) {
		tsm_change(t, t->gap < TSM_SILENCE_HOP ? t->gap : TSM_SILENCE_HOP);
		return;
	}
	if (t->gap < TSM_GAP_MIN) {
		t->open = false;
		tsm_copy(t, t->hop);
		return;
	}

	lag = tsm_search(t, &best);
	t->hop = lag;
	if ((s32)lag > t->gap) {
		t->open = false;
		tsm_copy(t, lag);
		return;
	}
	if ((s32)lag > 2 * t->tokens || !tsm_accept(t, tsm_quality(t, lag, best))) {
		tsm_copy(t, lag);
		return;
	}

	t->tries = 0;
	tsm_change(t, lag);
}

/**
 * tsm_block() - take one output block of the time-scale modification unit
 * @t: unit state
 * @out: takes TSM_BLOCK samples
 *
 * The unit copies the decoded signal while no action is open. While an
 * action is open it removes or repeats pitch periods, or up to 10 ms of
 * silence, with a cross-fade of TSM_FADE samples.
 *
 * Return: true with a block in @out, false if the unit needs tsm_feed()
 * first.
 */
bool tsm_block(struct tsm *t, s16 *out)
{
	while (t->out_len < TSM_BLOCK) {
		if (t->look < TSM_LOOK_MIN)
			return false;

		switch (t->step) {
		case TSM_STEP_REMOVE_FADE:
			tsm_remove_fade(t);
			break;
		case TSM_STEP_INSERT_COPY:
			tsm_copy(t, t->hop);
			t->step = TSM_STEP_DECIDE;
			break;
		case TSM_STEP_DECIDE:
			tsm_decide(t);
			break;
		}
	}

	memcpy(out, t->out, TSM_BLOCK * sizeof(*out));
	t->out_len -= TSM_BLOCK;
	memmove(t->out, &t->out[TSM_BLOCK], t->out_len * sizeof(t->out[0]));

	return true;
}

/**
 * tsm_feed() - give one decoded frame to the unit
 * @t: unit state
 * @frame: TSM_BLOCK decoded samples
 *
 * This is an input step: the token count of the rate limit grows by the
 * slope of the open action. Call it only after tsm_block() returned false.
 */
void tsm_feed(struct tsm *t, const s16 *frame)
{
	memcpy(&t->x[TSM_HISTORY + t->look], frame, TSM_BLOCK * sizeof(*frame));
	t->look += TSM_BLOCK;

	if (t->open)
		t->tokens += t->slope;
	if (t->tokens > t->gap)
		t->tokens = t->gap;
}

/**
 * tsm_request() - open an action that changes the delay
 * @t: unit state
 * @insert: true to raise the delay, false to lower it
 * @gap: number of samples to insert or to remove
 *
 * A new request replaces an open action.
 */
void tsm_request(struct tsm *t, bool insert, u32 gap)
{
	t->open = true;
	t->insert = insert;
	t->gap = gap < TSM_GAP_MAX ? gap : TSM_GAP_MAX;
	t->slope = TSM_RATE_FACTOR * TSM_SIGMA;
}

/**
 * tsm_init() - put the unit into its start state
 * @t: unit state
 */
void tsm_init(struct tsm *t)
{
	memset(t, 0, sizeof(*t));
	t->hop = TSM_SILENCE_HOP;
}
