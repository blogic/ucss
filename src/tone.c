// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/string.h>
#include <ucss/tone.h>
#include <ucss/tone_tables.h>

#define TONE_PHASE_BITS		32
#define TONE_INDEX_SHIFT	24
#define TONE_FRAC_SHIFT		9
#define TONE_FRAC_MASK		0x7fff
#define TONE_Q15_SHIFT		15
#define TONE_GAIN_ONE		(1 << TONE_Q15_SHIFT)
#define TONE_RAMP_MS		5
#define TONE_SAMPLES_PER_MS	(TONE_RATE / 1000)
#define TONE_RAMP_STEP		(TONE_GAIN_ONE / (TONE_RAMP_MS * TONE_SAMPLES_PER_MS))

static s32 tone_sine(u32 phase)
{
	unsigned int index = phase >> TONE_INDEX_SHIFT;
	s32 frac = (phase >> TONE_FRAC_SHIFT) & TONE_FRAC_MASK;
	s32 a = tone_sin[index];
	s32 b = tone_sin[(index + 1) % TONE_SIN_STEPS];

	return a + (((b - a) * frac) >> TONE_Q15_SHIFT);
}

static s32 tone_sample(struct tone *t)
{
	unsigned int g;
	s32 v = 0;

	for (g = 0; g < TONE_GENERATORS; g++) {
		if (t->step[g])
			v += (tone_sine(t->phase[g]) * t->prog.level) >> TONE_Q15_SHIFT;
		t->phase[g] += t->step[g];
	}

	return v;
}

static void tone_segment_enter(struct tone *t)
{
	const struct tone_segment *seg = &t->prog.seg[t->seg];
	unsigned int g;

	t->seg_pos = 0;
	t->sound = seg->freq[0] || seg->freq[1];
	if (!t->sound)
		return;

	for (g = 0; g < TONE_GENERATORS; g++)
		t->step[g] = ((u64)seg->freq[g] << TONE_PHASE_BITS) / TONE_RATE;
}

static void tone_gain_step(struct tone *t)
{
	bool sound = t->sound && !t->stopping;

	if (sound && t->gain < TONE_GAIN_ONE)
		t->gain += TONE_RAMP_STEP;
	if (!sound && t->gain > 0)
		t->gain -= TONE_RAMP_STEP;
	if (t->gain > TONE_GAIN_ONE)
		t->gain = TONE_GAIN_ONE;
	if (t->gain < 0)
		t->gain = 0;
}

static void tone_advance(struct tone *t)
{
	u32 ms = t->prog.seg[t->seg].ms;

	t->elapsed++;
	if (t->prog.limit_ms &&
	    t->elapsed >= t->prog.limit_ms * TONE_SAMPLES_PER_MS)
		t->stopping = true;

	if (t->stopping || !ms || ++t->seg_pos < ms * TONE_SAMPLES_PER_MS)
		return;

	if (t->seg + 1 < t->prog.count) {
		t->seg++;
	} else if (t->prog.loop) {
		t->seg = t->prog.loop_from;
	} else {
		t->stopping = true;
		return;
	}

	tone_segment_enter(t);
}

/**
 * tone_start() - start a tone program
 * @t: tone state
 * @prog: the segments; each one sounds its frequencies for its time, a segment
 *	  without a frequency is a pause and a time of 0 has no end. A program
 *	  with the loop flag goes on at loop_from after its last segment.
 *	  limit_ms ends the tone after that time; 0 sets no limit.
 *
 * A program without a segment, or with loop_from outside its segments, starts
 * no tone.
 */
void tone_start(struct tone *t, const struct tone_program *prog)
{
	memset(t, 0, sizeof(*t));
	if (!prog->count || prog->count > TONE_SEGMENTS ||
	    prog->loop_from >= prog->count)
		return;

	t->prog = *prog;
	t->active = true;
	tone_segment_enter(t);
}

/**
 * tone_stop() - end a tone with a fade-out
 * @t: tone state
 */
void tone_stop(struct tone *t)
{
	t->stopping = true;
}

/**
 * tone_active() - tell whether a tone runs
 * @t: tone state
 *
 * Return: true from tone_start() until the program or the fade-out of
 * tone_stop() ends.
 */
bool tone_active(const struct tone *t)
{
	return t->active;
}

/**
 * tone_mix() - add the tone to a block of samples
 * @t: tone state
 * @mix: @count samples at TONE_RATE
 * @count: number of samples
 */
void tone_mix(struct tone *t, s32 *mix, unsigned int count)
{
	unsigned int i;

	for (i = 0; i < count && t->active; i++) {
		tone_gain_step(t);
		mix[i] += (tone_sample(t) * t->gain) >> TONE_Q15_SHIFT;
		tone_advance(t);
		if (t->stopping && !t->gain)
			t->active = false;
	}
}
