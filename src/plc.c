// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/plc.h>
#include <ucss/string.h>

#define PLC_Q15_SHIFT		15
#define PLC_GAIN_ONE		32768
#define PLC_GAIN_ROUND		16384
#define PLC_GAIN_FLOOR		33
#define PLC_GAIN_FALL_STEP	163
#define PLC_GAIN_RECOVERY_STEP	409
#define PLC_HOLD_STEPS		88
#define PLC_OVERLAP_START	5000
#define PLC_OVERLAP_JOIN	5000
#define PLC_JOIN_MAX		12
#define PLC_RETURN_MAX		8
#define PLC_CLASS_MID_CROSSINGS	20
#define PLC_CLASS_HIGH_CROSSINGS	40
#define PLC_CROSSINGS_LIMIT	8
#define PLC_CROSSINGS_SPAN	160
#define PLC_CROSSINGS_NONE	80
#define PLC_FINE_PRODUCTS	160
#define PLC_FINE_REACH		8
#define PLC_MEASURE_NONE	INT64_MIN

enum plc_class_id {
	PLC_CLASS_LOW,
	PLC_CLASS_MID,
	PLC_CLASS_HIGH,
	PLC_CLASS_NUM,
};

struct plc_class {
	u16 period_min;
	u16 period_max;
	u16 match;
	u8 shift;
	bool fine;
};

struct plc_set {
	u8 rate;
	u16 frame;
	u16 delay;
	u16 history;
	u16 overlap_return;
	bool classify;
	struct plc_class classes[PLC_CLASS_NUM];
};

static const struct plc_set plc_narrowband = {
	.rate = 1, .frame = 80, .delay = 16, .history = 240,
	.overlap_return = 6000,
	.classes = {
		[PLC_CLASS_LOW] = { .period_min = 16, .period_max = 128, .match = 30 },
	},
};

static const struct plc_set plc_wideband = {
	.rate = 2, .frame = 160, .delay = 32, .history = 640,
	.overlap_return = 20000, .classify = true,
	.classes = {
		[PLC_CLASS_LOW] = { .period_min = 40, .period_max = 320, .match = 320,
				    .shift = 3, .fine = true },
		[PLC_CLASS_MID] = { .period_min = 40, .period_max = 180, .match = 80,
				    .shift = 2, .fine = true },
		[PLC_CLASS_HIGH] = { .period_min = 20, .period_max = 80, .match = 40 },
	},
};

static s16 plc_fade(s32 out, s32 in, unsigned int i, unsigned int len)
{
	s32 den = 2 * (len + 1);
	s32 num = 2 * (out * (s32)(len - i) + in * (s32)(i + 1)) + den / 2;

	return num >= 0 ? num / den : -((den - 1 - num) / den);
}

static s64 plc_match(const s16 *seg, unsigned int lag, unsigned int len,
		     unsigned int stride)
{
	const s16 *past = seg - lag;
	s64 sum = 0;
	unsigned int i;

	for (i = 0; i < len; i += stride)
		sum += (s64)past[i] * (2 * seg[i] - past[i]);

	return sum;
}

static unsigned int plc_coarse(const struct plc *p, const struct plc_class *c)
{
	unsigned int shift = c->shift, stride = 1 << shift;
	unsigned int len = (c->match >> shift) << shift;
	unsigned int start = ((p->set->history >> shift) << shift) - len;
	unsigned int low = (c->period_min + (stride >> 1)) >> shift;
	unsigned int high = c->period_max >> shift;
	const s16 *seg = &p->hist[start];
	unsigned int k, best = 0;
	s64 m, top = 0, prev = plc_match(seg, (low - 1) << shift, len, stride);
	bool rising;

	for (k = low; k <= high; k++) {
		m = plc_match(seg, k << shift, len, stride);
		rising = m >= prev;
		prev = m;
		if (!best && !rising)
			continue;
		if (best && m <= top)
			continue;
		top = m;
		best = k;
	}

	return best << shift;
}

static s64 plc_fine_measure(const struct plc *p, const struct plc_class *c,
			    unsigned int period, unsigned int lag)
{
	unsigned int stride = (period - 1) / PLC_FINE_PRODUCTS + 1;

	if (lag < c->period_min || lag > c->period_max)
		return PLC_MEASURE_NONE;

	return plc_match(&p->hist[p->set->history - period], lag, period, stride);
}

static unsigned int plc_fine(const struct plc *p, const struct plc_class *c,
			     unsigned int period)
{
	s64 centre = plc_fine_measure(p, c, period, period);
	s64 up = plc_fine_measure(p, c, period, period + 1);
	s64 down = plc_fine_measure(p, c, period, period - 1);
	int dir = up > down ? 1 : -1;
	s64 m, prev = up > down ? up : down;
	int s;

	if (prev <= centre)
		return period;

	for (s = 1; s < PLC_FINE_REACH; s++) {
		m = plc_fine_measure(p, c, period, period + dir * (s + 1));
		if (m < prev)
			break;
		prev = m;
	}

	return period + dir * s;
}

static void plc_class_select(const struct plc *p, struct plc_class *c)
{
	const struct plc_set *set = p->set;
	unsigned int z = p->crossings, min;

	if (!set->classify || z + 1 < PLC_CLASS_MID_CROSSINGS)
		*c = set->classes[PLC_CLASS_LOW];
	else if (z + 1 < PLC_CLASS_HIGH_CROSSINGS)
		*c = set->classes[PLC_CLASS_MID];
	else
		*c = set->classes[PLC_CLASS_HIGH];

	if (!set->classify || z >= PLC_CROSSINGS_LIMIT)
		return;

	min = set->rate * (z ? PLC_CROSSINGS_SPAN / (z + 1) : PLC_CROSSINGS_NONE);
	if (min > c->period_min)
		c->period_min = min;
}

static unsigned int plc_period(const struct plc *p)
{
	struct plc_class c;
	unsigned int period;

	plc_class_select(p, &c);
	period = plc_coarse(p, &c);
	if (!period)
		return p->set->frame;

	return c.fine ? plc_fine(p, &c, period) : period;
}

static unsigned int plc_overlap(unsigned int period, unsigned int factor,
				unsigned int max)
{
	unsigned int len = (period * factor) >> PLC_Q15_SHIFT;

	return len < max ? len : max;
}

static void plc_setup(struct plc *p, unsigned int period)
{
	const struct plc_set *set = p->set;
	s16 *end = &p->hist[set->history];
	unsigned int start = plc_overlap(period, PLC_OVERLAP_START, set->delay);
	unsigned int join = plc_overlap(period, PLC_OVERLAP_JOIN,
					PLC_JOIN_MAX * set->rate);
	unsigned int i;

	memcpy(p->pitch, end - period, (period - join) * sizeof(p->pitch[0]));
	for (i = 0; i < join; i++)
		p->pitch[period - join + i] = plc_fade(end[(int)i - (int)join],
						       end[(int)i - (int)join - (int)period],
						       i, join);
	for (i = 0; i < start; i++)
		end[(int)i - (int)start] = plc_fade(end[(int)i - (int)start],
						    end[(int)i - (int)start - (int)period],
						    i, start);

	p->period = period;
	p->phase = 0;
	p->gain_state = PLC_GAIN_HOLD;
	p->hold_rest = PLC_HOLD_STEPS;
	p->loss = true;
}

static void plc_gain_step(struct plc *p)
{
	switch (p->gain_state) {
	case PLC_GAIN_HOLD:
		if (p->hold_rest) {
			p->hold_rest--;
			break;
		}
		p->gain_state = PLC_GAIN_FALL;
		__attribute__((fallthrough));
	case PLC_GAIN_FALL:
		p->gain -= PLC_GAIN_FALL_STEP;
		if (p->gain > PLC_GAIN_FLOOR)
			break;
		p->gain = PLC_GAIN_FLOOR;
		p->gain_state = PLC_GAIN_FLOOR;
		break;
	case PLC_GAIN_RECOVERY:
		p->gain += PLC_GAIN_RECOVERY_STEP;
		if (p->gain < PLC_GAIN_ONE)
			break;
		p->gain = PLC_GAIN_ONE;
		p->gain_state = PLC_GAIN_PASS;
		break;
	default:
		break;
	}
}

static void plc_output(struct plc *p, s16 *y)
{
	const struct plc_set *set = p->set;
	const s16 *v = &p->hist[set->history - set->frame - set->delay];
	unsigned int n, r;

	for (n = 0; n < set->frame; n += set->rate) {
		plc_gain_step(p);
		for (r = 0; r < set->rate; r++)
			y[n + r] = (v[n + r] * p->gain + PLC_GAIN_ROUND) >> PLC_Q15_SHIFT;
	}
}

static void plc_history_shift(struct plc *p)
{
	const struct plc_set *set = p->set;

	memmove(p->hist, &p->hist[set->frame],
		(set->history - set->frame) * sizeof(p->hist[0]));
}

static void plc_history_rebuild(struct plc *p)
{
	unsigned int phase = p->phase;
	int i;

	for (i = p->set->history - p->set->frame - 1; i >= 0; i--) {
		phase = phase ? phase - 1 : p->period - 1;
		p->hist[i] = p->pitch[phase];
	}
}

static void plc_return(struct plc *p, s16 *frame)
{
	unsigned int len = plc_overlap(p->period, p->set->overlap_return,
				       PLC_RETURN_MAX * p->set->rate);
	unsigned int i, phase = p->phase;

	for (i = 0; i < len; i++) {
		frame[i] = plc_fade(p->pitch[phase], frame[i], i, len);
		phase = phase + 1 == p->period ? 0 : phase + 1;
	}

	p->gain_state = p->gain == PLC_GAIN_ONE ? PLC_GAIN_PASS : PLC_GAIN_RECOVERY;
	p->loss = false;
}

/**
 * plc_lost() - give the output frame for a lost frame
 * @p: concealment state
 * @y: takes one frame: 80 samples in the narrowband set, 160 in the wideband
 *
 * The first lost frame of a loss runs the pitch search and builds the pitch
 * buffer. Each lost frame is a cyclic copy of that buffer. The gain holds for
 * 11 ms and then falls to the floor in 25 ms.
 */
void plc_lost(struct plc *p, s16 *y)
{
	const struct plc_set *set = p->set;
	s16 *frame = &p->hist[set->history - set->frame];
	unsigned int n;

	if (!p->loss)
		plc_setup(p, plc_period(p));

	plc_history_shift(p);
	for (n = 0; n < set->frame; n++) {
		frame[n] = p->pitch[p->phase];
		p->phase = p->phase + 1 == p->period ? 0 : p->phase + 1;
	}

	plc_output(p, y);
}

/**
 * plc_good() - pass a decoded frame through the unit
 * @p: concealment state
 * @x: decoded frame
 * @y: takes one frame, the signal of the unit with a delay of 2 ms
 *
 * The first good frame after a loss starts with a cross-fade from the
 * repeated signal, and the gain recovers in 10 ms.
 */
void plc_good(struct plc *p, const s16 *x, s16 *y)
{
	const struct plc_set *set = p->set;
	s16 *frame = &p->hist[set->history - set->frame];
	unsigned int n, crossings = 0;

	if (p->loss)
		plc_history_rebuild(p);
	else
		plc_history_shift(p);

	for (n = 0; n < set->frame; n++)
		frame[n] = x[n] == INT16_MIN ? INT16_MIN + 1 : x[n];
	for (n = 1; n < set->frame; n++)
		crossings += (frame[n] < 0) != (frame[n - 1] < 0);
	p->crossings = crossings;

	if (p->loss)
		plc_return(p, frame);

	plc_output(p, y);
}

/**
 * plc_init() - put the concealment unit into its start state
 * @p: concealment state
 * @wideband: true for a decoder at 16000 Hz, false for 8000 Hz
 */
void plc_init(struct plc *p, bool wideband)
{
	memset(p, 0, sizeof(*p));
	p->set = wideband ? &plc_wideband : &plc_narrowband;
	p->gain = PLC_GAIN_ONE;
}
