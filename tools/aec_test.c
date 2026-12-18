// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/aec.c"
#include "../src/aec_post.c"

#define TEST_SECONDS		30
#define TEST_PATH_TAPS		240
#define TEST_PATH_DELAY		16
#define TEST_PATH_DECAY		40.0
#define TEST_ERL_DB		11.0
#define TEST_REF_DBFS		-20.0
#define TEST_NOISE_DBFS		-41.0
#define TEST_BURST_S		1
#define TEST_LEAD_S		3
#define TEST_FULL_SCALE		32768.0
#define TEST_WAV_HEADER		44
#define TEST_SINE_AMP		5793.0
#define TEST_SINE_HZ		1000.0
#define TEST_NOISE_RMS		100.0
#define TEST_AR1		1.8476
#define TEST_AR2		(-0.9025)

static event_handler_t test_handler;
static bool test_pending;

int event_register(enum event_id event, event_handler_t handler, void *arg)
{
	(void)event;
	(void)arg;
	test_handler = handler;

	return 0;
}

void event_post(enum event_id event)
{
	(void)event;
	test_pending = true;
}

int log_printf(const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vprintf(fmt, ap);
	va_end(ap);

	return n;
}

u32 time_us(void)
{
	return 0;
}

static double test_gauss(void)
{
	double u1 = (rand() + 1.0) / (RAND_MAX + 2.0);
	double u2 = (rand() + 1.0) / (RAND_MAX + 2.0);

	return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}

static s16 test_sat(double v)
{
	if (v > INT16_MAX)
		return INT16_MAX;
	if (v < INT16_MIN)
		return INT16_MIN;

	return (s16)lrint(v);
}

static unsigned int test_wav_load(const char *path, s16 *buf, unsigned int max)
{
	FILE *f = fopen(path, "rb");
	size_t n;

	if (!f)
		return 0;
	fseek(f, TEST_WAV_HEADER, SEEK_SET);
	n = fread(buf, sizeof(*buf), max, f);
	fclose(f);

	return n;
}

int main(int argc, char **argv)
{
	unsigned int total = TEST_SECONDS * AEC_RATE;
	double path[TEST_PATH_TAPS] = { 0 };
	double *x = calloc(total, sizeof(*x));
	s16 *z = calloc(total, sizeof(*z));
	s16 *out = calloc(total, sizeof(*out));
	double energy = 0, gain, ref_rms, noise_rms, hp = 0, lp = 0, px = 0;
	double ar, ar1 = 0, ar2 = 0, burst_energy = 0, burst_rms;
	bool coloured = argc > 1 && !strcmp(argv[1], "speech");
	unsigned int i, k, sec, burst_count = 0;

	if (!x || !z || !out)
		return 1;

	srand(1);
	for (k = TEST_PATH_DELAY; k < TEST_PATH_TAPS; k++) {
		path[k] = test_gauss() * exp(-(double)(k - TEST_PATH_DELAY) / TEST_PATH_DECAY);
		energy += path[k] * path[k];
	}
	gain = pow(10.0, -TEST_ERL_DB / 20.0) / sqrt(energy);
	for (k = 0; k < TEST_PATH_TAPS; k++)
		path[k] *= gain;

	ref_rms = TEST_FULL_SCALE * pow(10.0, TEST_REF_DBFS / 20.0);
	noise_rms = TEST_FULL_SCALE * pow(10.0, TEST_NOISE_DBFS / 20.0);
	for (i = 0; i < total; i++) {
		double g = test_gauss();
		sec = i / AEC_RATE;

		hp = 0.89 * (hp + g - px);
		px = g;
		lp = 0.27 * hp + 0.73 * lp;
		ar = lp;
		if (coloured) {
			ar = lp + TEST_AR1 * ar1 + TEST_AR2 * ar2;
			ar2 = ar1;
			ar1 = ar;
		}
		if (sec >= TEST_LEAD_S && (sec - TEST_LEAD_S) % (2 * TEST_BURST_S) < TEST_BURST_S) {
			x[i] = ar;
			burst_energy += ar * ar;
			burst_count++;
		}
	}

	burst_rms = sqrt(burst_energy / burst_count);
	for (i = 0; i < total; i++)
		x[i] = test_sat(x[i] / burst_rms * ref_rms);

	for (i = 0; i < total; i++) {
		double acc = noise_rms * test_gauss();

		for (k = 0; k < TEST_PATH_TAPS && k <= i; k++)
			acc += path[k] * x[i - k];
		z[i] = test_sat(acc);
	}

	if (argc > 1 && (!strcmp(argv[1], "sine") || !strcmp(argv[1], "noise"))) {
		bool sine = !strcmp(argv[1], "sine");

		for (i = 0; i < total; i++) {
			x[i] = 0;
			z[i] = sine ? test_sat(TEST_SINE_AMP * sin(2.0 * M_PI * TEST_SINE_HZ * i / AEC_RATE)) :
				      test_sat(TEST_NOISE_RMS * test_gauss());
		}
	}

	if (argc > 3 && !strcmp(argv[1], "replay")) {
		s16 *buf = calloc(total, sizeof(*buf));
		unsigned int n;

		if (!buf)
			return 1;
		n = test_wav_load(argv[2], buf, total);
		for (i = 0; i < total; i++)
			x[i] = i < n ? buf[i] : 0;
		n = test_wav_load(argv[3], z, total);
		for (i = n; i < total; i++)
			z[i] = 0;
		free(buf);
	}

	aec_init();
	if (getenv("AEC_MODE"))
		aec_mode_set(atoi(getenv("AEC_MODE")));
	for (i = 0; i + AEC_TICK_SAMPLES <= total; i += AEC_TICK_SAMPLES) {
		s16 mic[AEC_TICK_SAMPLES], ref[AEC_TICK_SAMPLES];

		for (k = 0; k < AEC_TICK_SAMPLES; k++) {
			mic[k] = z[i + k];
			ref[k] = (s16)x[i + k];
		}
		aec_push(mic, ref);
		if (test_pending) {
			test_pending = false;
			test_handler(NULL);
		}
		aec_pop(&out[i]);
	}

	for (sec = 0; sec + 1 < TEST_SECONDS; sec++) {
		double ze = 0, oe = 0, xe = 0;

		for (i = sec * AEC_RATE; i < (sec + 1) * AEC_RATE; i++) {
			unsigned int o = i + AEC_PREFILL;

			ze += (double)z[i] * z[i];
			xe += x[i] * x[i];
			oe += (double)out[o] * out[o];
		}
		printf("second %2u: ref %6.1f dBFS, mic %6.1f dBFS, out %6.1f dBFS, erle %5.1f dB\n",
		       sec, 10 * log10(xe / AEC_RATE / TEST_FULL_SCALE / TEST_FULL_SCALE + 1e-12),
		       10 * log10(ze / AEC_RATE / TEST_FULL_SCALE / TEST_FULL_SCALE + 1e-12),
		       10 * log10(oe / AEC_RATE / TEST_FULL_SCALE / TEST_FULL_SCALE + 1e-12),
		       10 * log10((ze + 1) / (oe + 1)));
	}

	free(x);
	free(z);
	free(out);

	return 0;
}
