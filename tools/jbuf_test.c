// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/jbuf.c"

#define TEST_FRAME_TS		80
#define TEST_BASE_TS		0xfffffe00u
#define TEST_NOMINAL_PULLS	6
#define TEST_RATE_FACTOR	2
#define TEST_PT			8
#define TEST_RANDOM_PACKETS	20000

static unsigned int test_failures;

static void test_check(bool ok, const char *what)
{
	printf("%s: %s\n", ok ? "pass" : "FAIL", what);
	if (!ok)
		test_failures++;
}

static void test_put(struct jbuf *jb, unsigned int frame)
{
	u8 data[JBUF_FRAME_BYTES];

	memset(data, frame, sizeof(data));
	jbuf_put(jb, TEST_BASE_TS + frame * TEST_FRAME_TS, frame, TEST_PT, data,
		 sizeof(data));
}

static int test_pull(struct jbuf *jb)
{
	struct jbuf_request req;
	struct jbuf_pkt pkt;

	if (jbuf_pull(jb, &pkt, &req) != JBUF_SPEECH)
		return -1;

	return (pkt.ts - TEST_BASE_TS) / TEST_FRAME_TS;
}

static void test_start_delay(void)
{
	struct jbuf jb;
	unsigned int pull, first = 0;

	jbuf_init(&jb, TEST_FRAME_TS, TEST_RATE_FACTOR);
	test_check(test_pull(&jb) < 0, "pull before the first packet gives an erasure");

	test_put(&jb, 0);
	for (pull = 1; pull <= 2 * TEST_NOMINAL_PULLS && !first; pull++) {
		test_put(&jb, pull);
		if (test_pull(&jb) == 0)
			first = pull;
	}
	test_check(first == TEST_NOMINAL_PULLS, "first packet plays at pull 6");
}

static void test_fill(struct jbuf *jb, unsigned int *next)
{
	unsigned int i;

	jbuf_init(jb, TEST_FRAME_TS, TEST_RATE_FACTOR);
	for (i = 0; i < TEST_NOMINAL_PULLS; i++)
		test_put(jb, (*next)++);
	for (i = 1; i < TEST_NOMINAL_PULLS; i++)
		test_pull(jb);
}

static void test_loss_and_order(void)
{
	unsigned int next = 0, i, erasures = 0;
	int last = -1, got;
	bool ordered = true;
	struct jbuf jb;

	test_fill(&jb, &next);
	for (i = 0; i < 40; i++, next++) {
		if (i == 10) {
			test_put(&jb, next + 1);
			test_put(&jb, next);
		} else if (i != 11 && i != 20) {
			test_put(&jb, next);
		}
		if (i == 25) {
			test_put(&jb, next);
			test_put(&jb, next - 3);
		}
		got = test_pull(&jb);
		if (got < 0) {
			erasures++;
			continue;
		}
		ordered &= got > last;
		last = got;
	}
	test_check(erasures == 1, "one lost packet gives one erasure");
	test_check(ordered, "packets play in timestamp order, none twice");
	test_check(jb.stats.duplicates == 2, "duplicates are counted, also near the queue head");
}

static void test_head_duplicate(void)
{
	unsigned int next = 0, i, erasures = 0;
	struct jbuf jb;

	test_fill(&jb, &next);
	test_put(&jb, next - TEST_NOMINAL_PULLS + (TEST_NOMINAL_PULLS - 1));
	for (i = 0; i < 20; i++) {
		test_put(&jb, next++);
		if (test_pull(&jb) < 0)
			erasures++;
	}
	test_check(erasures == 0 && jb.stats.restarts == 0,
		   "a duplicate of the queue head does not block the queue");
}

static void test_jump(void)
{
	unsigned int next = 0, i, first = 0;
	struct jbuf jb;

	test_fill(&jb, &next);
	next += 1000;
	test_put(&jb, next);
	for (i = 1; i <= 2 * TEST_NOMINAL_PULLS && !first; i++) {
		test_put(&jb, next + i);
		if (test_pull(&jb) == (int)next)
			first = i;
	}
	test_check(jb.stats.restarts == 1 && first == TEST_NOMINAL_PULLS,
		   "a timestamp jump restarts and plays after 6 pulls");
}

static void test_late_burst(void)
{
	unsigned int next = 0, i, played = 0;
	struct jbuf jb;

	test_fill(&jb, &next);
	for (i = 0; i < TEST_NOMINAL_PULLS + 4; i++)
		test_pull(&jb);
	for (i = 0; i < 4; i++)
		test_put(&jb, next + i);
	for (i = 0; i < 4; i++)
		played += test_pull(&jb) == (int)(next + i);
	test_check(jb.stats.resyncs == 1 && played == 4,
		   "a late burst after 3 erasures resynchronises and plays");
}

static void test_random(void)
{
	unsigned int frame = 0, i, held;
	u32 arrived = 0;
	struct jbuf jb;

	srand(3);
	jbuf_init(&jb, TEST_FRAME_TS, TEST_RATE_FACTOR);
	for (i = 0; i < TEST_RANDOM_PACKETS; i++) {
		unsigned int r = rand() % 100;

		if (r < 5) {
			frame++;
		} else if (r < 10 && frame > 4) {
			test_put(&jb, frame - 1 - rand() % 4);
			arrived++;
		} else if (r < 12) {
			frame += 30 + rand() % 50;
		}
		if (r % 7) {
			test_put(&jb, frame++);
			arrived++;
		}
		if (r % 5)
			test_pull(&jb);
	}
	held = jb.depth + jb.hold_depth;
	test_check(arrived == jb.stats.played + jb.stats.late_discarded +
		   jb.stats.duplicates + jb.stats.dropped + held,
		   "arrived = played + discarded + held");
	printf("  random run: %u arrived, %u played, %u erasures, %u late discarded, %u held late, %u duplicates, %u dropped, %u restarts, %u resyncs\n",
	       arrived, jb.stats.played, jb.stats.erasures, jb.stats.late_discarded,
	       jb.stats.late_held, jb.stats.duplicates, jb.stats.dropped,
	       jb.stats.restarts, jb.stats.resyncs);
}

int main(void)
{
	test_start_delay();
	test_loss_and_order();
	test_head_duplicate();
	test_jump();
	test_late_burst();
	test_random();

	return test_failures ? 1 : 0;
}
