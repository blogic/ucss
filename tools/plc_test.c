// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/plc.c"

#define TEST_FRAMES		40
#define TEST_FRAME_MAX		160
#define TEST_AMP		8000.0
#define TEST_LOSS_AT		8
#define TEST_IMPULSE		10000
#define TEST_GAIN_FLOOR		33
#define TEST_GAIN_ONE		32768

struct test_run {
	bool wideband;
	unsigned int frame;
	unsigned int delay;
	unsigned int period;
	s16 in[TEST_FRAMES * TEST_FRAME_MAX];
	s16 out[TEST_FRAMES * TEST_FRAME_MAX];
	s32 gain_min;
	s32 gain_max;
};

static int test_failures;

static void test_check(bool ok, const char *what)
{
	printf("%s: %s\n", ok ? "pass" : "FAIL", what);
	test_failures += !ok;
}

static void test_tone(struct test_run *run)
{
	unsigned int i;

	for (i = 0; i < TEST_FRAMES * run->frame; i++)
		run->in[i] = lrint(TEST_AMP * sin(2 * M_PI * i / run->period));
}

static void test_play(struct test_run *run, const bool *lost)
{
	struct plc plc;
	unsigned int f;

	plc_init(&plc, run->wideband);
	run->gain_min = TEST_GAIN_ONE;
	run->gain_max = 0;
	for (f = 0; f < TEST_FRAMES; f++) {
		if (lost[f])
			plc_lost(&plc, &run->out[f * run->frame]);
		else
			plc_good(&plc, &run->in[f * run->frame], &run->out[f * run->frame]);
		if (plc.gain < run->gain_min)
			run->gain_min = plc.gain;
		if (plc.gain > run->gain_max)
			run->gain_max = plc.gain;
	}
}

static int test_diff_max(const struct test_run *run, unsigned int first,
			 unsigned int frames)
{
	unsigned int i;
	int diff, max = 0;

	for (i = first * run->frame; i < (first + frames) * run->frame; i++) {
		diff = abs(run->out[i] - run->in[i - run->delay]);
		if (diff > max)
			max = diff;
	}

	return max;
}

static unsigned int test_peak_at(const struct test_run *run)
{
	unsigned int i, at = 0;

	for (i = 0; i < TEST_FRAMES * run->frame; i++)
		if (abs(run->out[i]) > abs(run->out[at]))
			at = i;

	return at;
}

static void test_set(bool wideband, const char *name)
{
	static struct test_run run;
	bool lost[TEST_FRAMES] = { false };
	unsigned int at, i;
	char what[160];

	memset(&run, 0, sizeof(run));
	run.wideband = wideband;
	run.frame = wideband ? 160 : 80;
	run.delay = wideband ? 32 : 16;
	run.period = wideband ? 160 : 40;

	at = (TEST_LOSS_AT + 1) * run.frame + run.frame / 2;
	run.in[at] = TEST_IMPULSE;
	test_play(&run, lost);
	snprintf(what, sizeof(what), "%s: an impulse leaves %u samples later", name, run.delay);
	test_check(test_peak_at(&run) == at + run.delay, what);
	lost[TEST_LOSS_AT] = true;
	test_play(&run, lost);
	snprintf(what, sizeof(what), "%s: the delay is equal after a lost frame", name);
	test_check(test_peak_at(&run) == at + run.delay, what);

	test_tone(&run);
	test_play(&run, lost);
	snprintf(what, sizeof(what), "%s: a tone with one lost frame has no step (largest difference %d)",
		 name, test_diff_max(&run, TEST_LOSS_AT, 3));
	test_check(test_diff_max(&run, TEST_LOSS_AT, 3) <= 1 && run.gain_min == TEST_GAIN_ONE, what);

	for (i = 0; i < 6; i++)
		lost[TEST_LOSS_AT + i] = true;
	test_play(&run, lost);
	snprintf(what, sizeof(what), "%s: a loss of 60 ms falls to the floor and recovers (gain %d to %d)",
		 name, run.gain_min, run.gain_max);
	test_check(run.gain_min == TEST_GAIN_FLOOR && run.gain_max == TEST_GAIN_ONE &&
		   abs(run.out[(TEST_LOSS_AT + 5) * run.frame + run.frame / 4]) <= 9 &&
		   test_diff_max(&run, TEST_LOSS_AT + 8, 2) <= 1, what);

	memset(lost, 0, sizeof(lost));
	for (i = 0; i < 10; i++)
		lost[TEST_LOSS_AT + i] = i != 4;
	test_play(&run, lost);
	snprintf(what, sizeof(what), "%s: loss, one good frame, loss keeps the gain in range (%d to %d)",
		 name, run.gain_min, run.gain_max);
	test_check(run.gain_min == TEST_GAIN_FLOOR && run.gain_max == TEST_GAIN_ONE, what);

	memset(run.in, 0, sizeof(run.in));
	memset(lost, 1, 4);
	test_play(&run, lost);
	for (i = 0, at = 0; i < TEST_FRAMES * run.frame; i++)
		at += run.out[i] != 0;
	snprintf(what, sizeof(what), "%s: a loss on an empty history gives zero samples", name);
	test_check(!at, what);
}

int main(void)
{
	test_set(false, "narrowband");
	test_set(true, "wideband");

	return test_failures ? 1 : 0;
}
