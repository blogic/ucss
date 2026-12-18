// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dtmf.c"
#include "../src/tone.c"

#define TEST_RATE		16000
#define TEST_CHUNK		160
#define TEST_DIGITS		16
#define TEST_TONE_MS		80
#define TEST_PAUSE_MS		80
#define TEST_SHORT_MS		10
#define TEST_LEVEL		4000
#define TEST_LOW_LEVEL		200
#define TEST_NOISE		300.0
#define TEST_TWIST_DB		6.0
#define TEST_DRIFT		1.015
#define TEST_DIAL_HZ		425
#define TEST_DIAL_LEVEL		2000
#define TEST_SPEECH_S		20
#define TEST_MAX		(TEST_RATE * 40)

static const double test_rows[] = { 697, 770, 852, 941 };
static const double test_cols[] = { 1209, 1336, 1477, 1633 };
static const u8 test_order[TEST_DIGITS] = {
	1, 2, 3, 12, 4, 5, 6, 13, 7, 8, 9, 14, 10, 0, 11, 15,
};

struct test_signal {
	s16 x[TEST_MAX];
	unsigned int len;
};

struct test_seen {
	u8 event[64];
	u16 duration[64];
	unsigned int starts;
	unsigned int ends;
};

static struct test_signal sig;
static int test_failures;

static void test_check(bool ok, const char *what)
{
	printf("%s: %s\n", ok ? "pass" : "FAIL", what);
	test_failures += !ok;
}

static double test_noise(void)
{
	return (rand() / (double)RAND_MAX) * 2 - 1;
}

static void test_add(double f1, double a1, double f2, double a2, unsigned int ms,
		     double noise)
{
	unsigned int n, count = ms * TEST_RATE / 1000;

	for (n = 0; n < count && sig.len < TEST_MAX; n++, sig.len++)
		sig.x[sig.len] = lrint(a1 * sin(2 * M_PI * f1 * n / TEST_RATE) +
				       a2 * sin(2 * M_PI * f2 * n / TEST_RATE) +
				       noise * test_noise());
}

static void test_digits(double low, double high, double drift, unsigned int tone_ms,
			double noise, double extra_hz, double extra_level)
{
	unsigned int i, start;

	sig.len = 0;
	test_add(0, 0, 0, 0, TEST_PAUSE_MS, noise);
	for (i = 0; i < TEST_DIGITS; i++) {
		test_add(test_rows[i / 4] * drift, low, test_cols[i % 4] * drift,
			 high, tone_ms, noise);
		test_add(0, 0, 0, 0, TEST_PAUSE_MS, noise);
	}

	for (start = 0; extra_hz && start < sig.len; start++)
		sig.x[start] += lrint(extra_level *
				      sin(2 * M_PI * extra_hz * start / TEST_RATE));
}

static void test_detect(struct test_seen *seen)
{
	struct dtmf_result result;
	struct dtmf d;
	unsigned int pos = 0, end, used;

	memset(seen, 0, sizeof(*seen));
	dtmf_init(&d);
	while (pos < sig.len) {
		end = pos + TEST_CHUNK > sig.len ? sig.len : pos + TEST_CHUNK;
		while (pos < end) {
			used = dtmf_run(&d, &sig.x[pos], end - pos, &result);
			pos += used;
			if (result.change == DTMF_CHANGE_START && seen->starts < 64)
				seen->event[seen->starts++] = result.event;
			if (result.change == DTMF_CHANGE_END && seen->ends < 64)
				seen->duration[seen->ends++] = result.duration_ms;
		}
	}
}

static bool test_all_digits(const struct test_seen *seen)
{
	return seen->starts == TEST_DIGITS && seen->ends == TEST_DIGITS &&
	       !memcmp(seen->event, test_order, TEST_DIGITS);
}

static bool test_durations(const struct test_seen *seen, unsigned int lo,
			   unsigned int hi)
{
	unsigned int i;

	for (i = 0; i < seen->ends; i++)
		if (seen->duration[i] < lo || seen->duration[i] > hi)
			return false;

	return true;
}

static void test_speech(void)
{
	unsigned int n;
	double f = 180, phase = 0, env;

	sig.len = TEST_SPEECH_S * TEST_RATE;
	for (n = 0; n < sig.len; n++) {
		if (n % 800 == 0)
			f = 100 + 250 * (rand() / (double)RAND_MAX);
		env = 0.5 + 0.5 * sin(2 * M_PI * 3 * n / TEST_RATE);
		phase += 2 * M_PI * f / TEST_RATE;
		sig.x[n] = lrint(env * TEST_LEVEL *
				 (sin(phase) + 0.5 * sin(2 * phase) +
				  0.4 * sin(3 * phase) + 0.3 * sin(5 * phase) +
				  0.2 * sin(7 * phase)) / 2 +
				 TEST_NOISE * test_noise());
	}
}

static void test_tone(void)
{
	static const struct tone_program prog = {
		.seg = { { { 697, 1209 }, 100 }, { { 0, 0 }, 100 } },
		.count = 2,
		.loop = true,
		.level = TEST_LEVEL,
	};
	static s32 mix[TEST_RATE];
	struct test_seen seen;
	struct tone t;
	unsigned int n, loud = 0, quiet = 0;
	s32 peak = 0;

	memset(mix, 0, sizeof(mix));
	tone_start(&t, &prog);
	tone_mix(&t, mix, TEST_RATE / 2);
	tone_stop(&t);
	tone_mix(&t, mix + TEST_RATE / 2, TEST_RATE / 2);

	for (n = 0; n < TEST_RATE / 2; n++) {
		bool on = (n % 3200) < 1600;

		if (abs(mix[n]) > peak)
			peak = abs(mix[n]);
		loud += on && abs(mix[n]) > TEST_LEVEL;
		quiet += !on && (n % 3200) > 1600 + 100 && mix[n];
		sig.x[n] = mix[n];
	}
	sig.len = TEST_RATE / 2;
	test_detect(&seen);

	test_check(peak > 2 * TEST_LEVEL * 95 / 100 && peak <= 2 * TEST_LEVEL,
		   "tone generator: peak level of two frequencies");
	test_check(loud > 0 && !quiet, "tone generator: cadence with silent pauses");
	test_check(!tone_active(&t), "tone generator: stop ends the tone");
	test_check(seen.starts == 3 && seen.event[0] == 1 && seen.event[2] == 1,
		   "tone generator: the detector reads the pair as digit 1");
}

int main(void)
{
	struct test_seen seen;

	srand(1);

	test_digits(TEST_LEVEL, TEST_LEVEL, 1.0, TEST_TONE_MS, 0, 0, 0);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 clean digits in order");
	test_check(test_durations(&seen, 60, 100), "durations of 80 ms digits");

	test_digits(TEST_LEVEL, TEST_LEVEL, 1.0, 40, 0, 0, 0);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 digits of 40 ms");

	test_digits(TEST_LEVEL, TEST_LEVEL, 1.0, TEST_SHORT_MS, 0, 0, 0);
	test_detect(&seen);
	test_check(!seen.starts, "digits of 10 ms give no result");

	test_digits(TEST_LOW_LEVEL, TEST_LOW_LEVEL, 1.0, TEST_TONE_MS, 20, 0, 0);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 digits at -44 dBFS");

	test_digits(TEST_LEVEL, TEST_LEVEL, 1.0, TEST_TONE_MS, TEST_NOISE, 0, 0);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 digits with noise 22 dB down");

	test_digits(TEST_LEVEL, TEST_LEVEL / pow(10, TEST_TWIST_DB / 20), 1.0,
		    TEST_TONE_MS, 0, 0, 0);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 digits, high tone 6 dB down");

	test_digits(TEST_LEVEL / pow(10, TEST_TWIST_DB / 20), TEST_LEVEL, 1.0,
		    TEST_TONE_MS, 0, 0, 0);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 digits, low tone 6 dB down");

	test_digits(TEST_LEVEL, TEST_LEVEL, TEST_DRIFT, TEST_TONE_MS, 0, 0, 0);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 digits, frequencies 1.5 % high");

	test_digits(TEST_LEVEL, TEST_LEVEL, 2 - TEST_DRIFT, TEST_TONE_MS, 0, 0, 0);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 digits, frequencies 1.5 % low");

	test_digits(TEST_LEVEL, TEST_LEVEL, 1.0, TEST_TONE_MS, 0, TEST_DIAL_HZ,
		    TEST_DIAL_LEVEL);
	test_detect(&seen);
	test_check(test_all_digits(&seen), "16 digits over a 425 Hz tone 6 dB down");

	test_digits(0, 0, 1.0, TEST_TONE_MS, 0, TEST_DIAL_HZ, 4 * TEST_LEVEL);
	test_detect(&seen);
	test_check(!seen.starts, "a 425 Hz tone alone gives no result");

	test_speech();
	test_detect(&seen);
	printf("speech-like signal of %u s: %u false results\n", TEST_SPEECH_S,
	       seen.starts);
	test_check(!seen.starts, "speech-like signal gives no result");

	test_tone();

	return test_failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
