// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 Adtran Inc. */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/g722.h>
#include <ucss/string.h>

#define G722_SYNTH_SHIFT	11
#define G722_LOW_DET		32
#define G722_HIGH_DET		8

static const s32 qmf_coeff[G722_QMF_TAPS / 2] = {
	3, -11, 12, 32, -210, 951, 3876, -805, 362, -156, 53, -11,
};

static const s32 quantizer_level[32] = {
	0, 35, 72, 110, 150, 190, 233, 276,
	323, 370, 422, 473, 530, 587, 650, 714,
	786, 858, 940, 1023, 1121, 1219, 1339, 1458,
	1612, 1765, 1980, 2195, 2557, 2919, 0, 0,
};

static const u8 lower_code_negative[32] = {
	0, 63, 62, 31, 30, 29, 28, 27,
	26, 25, 24, 23, 22, 21, 20, 19,
	18, 17, 16, 15, 14, 13, 12, 11,
	10, 9, 8, 7, 6, 5, 4, 0,
};

static const u8 lower_code_positive[32] = {
	0, 61, 60, 59, 58, 57, 56, 55,
	54, 53, 52, 51, 50, 49, 48, 47,
	46, 45, 44, 43, 42, 41, 40, 39,
	38, 37, 36, 35, 34, 33, 32, 0,
};

static const s32 inverse_low_4[16] = {
	0, -20456, -12896, -8968, -6288, -4240, -2584, -1200,
	20456, 12896, 8968, 6288, 4240, 2584, 1200, 0,
};

static const s32 inverse_low_6[64] = {
	-136, -136, -136, -136, -24808, -21904, -19008, -16704,
	-14984, -13512, -12280, -11192, -10232, -9360, -8576, -7856,
	-7192, -6576, -6000, -5456, -4944, -4464, -4008, -3576,
	-3168, -2776, -2400, -2032, -1688, -1360, -1040, -728,
	24808, 21904, 19008, 16704, 14984, 13512, 12280, 11192,
	10232, 9360, 8576, 7856, 7192, 6576, 6000, 5456,
	4944, 4464, 4008, 3576, 3168, 2776, 2400, 2032,
	1688, 1360, 1040, 728, 432, 136, -432, -136,
};

static const s32 inverse_high_2[4] = { -7408, -1616, 7408, 1616 };
static const s32 lower_log_delta[8] = { -60, -30, 58, 172, 334, 538, 1198, 3042 };
static const s32 higher_log_delta[3] = { 0, -214, 798 };
static const u8 lower_region[16] = {
	0, 7, 6, 5, 4, 3, 2, 1, 7, 6, 5, 4, 3, 2, 1, 0,
};
static const u8 higher_region[4] = { 2, 1, 2, 1 };
static const u8 higher_code_negative[3] = { 0, 1, 0 };
static const u8 higher_code_positive[3] = { 0, 3, 2 };
static const s32 log_scale[32] = {
	2048, 2093, 2139, 2186, 2233, 2282, 2332, 2383,
	2435, 2489, 2543, 2599, 2656, 2714, 2774, 2834,
	2896, 2960, 3025, 3091, 3158, 3228, 3298, 3371,
	3444, 3520, 3597, 3676, 3756, 3838, 3922, 4008,
};

static int value_saturate(s32 value)
{
	if (value > 32767)
		return 32767;
	if (value < -32768)
		return -32768;
	return (int)value;
}

static int value_saturate15(int value)
{
	if (value > 16383)
		return 16383;
	if (value < -16384)
		return -16384;
	return value;
}

static void band_reset(struct g722_band *band, int det)
{
	memset(band, 0, sizeof(*band));
	band->det = det;
}

static void adpcm_reset(struct g722_adpcm *adpcm)
{
	memset(adpcm, 0, sizeof(*adpcm));
	band_reset(&adpcm->band[0], G722_LOW_DET);
	band_reset(&adpcm->band[1], G722_HIGH_DET);
}

static void predictor_update(struct g722_band *band, int difference)
{
	int ap[3];
	int bp[7];
	int sg[7];
	int sp;
	int wd1;
	int wd2;
	int wd3;
	unsigned int i;

	band->d[0] = difference;
	band->r[0] = value_saturate(band->s + difference);
	band->p[0] = value_saturate(band->sz + difference);
	for (i = 0; i < 3; i++)
		sg[i] = band->p[i] < 0;
	wd1 = value_saturate(band->a[1] * 4);
	wd2 = sg[0] == sg[1] ? -wd1 : wd1;
	if (wd2 > 32767)
		wd2 = 32767;
	wd3 = sg[0] == sg[2] ? 128 : -128;
	wd3 += wd2 >> 7;
	wd3 += (band->a[2] * 32512) >> 15;
	ap[2] = value_saturate(wd3);
	if (ap[2] > 12288)
		ap[2] = 12288;
	if (ap[2] < -12288)
		ap[2] = -12288;
	wd1 = sg[0] == sg[1] ? 192 : -192;
	wd2 = (band->a[1] * 32640) >> 15;
	ap[1] = value_saturate(wd1 + wd2);
	wd3 = value_saturate(15360 - ap[2]);
	if (ap[1] > wd3)
		ap[1] = wd3;
	if (ap[1] < -wd3)
		ap[1] = -wd3;
	wd1 = difference ? 128 : 0;
	sg[0] = difference < 0;
	for (i = 1; i < 7; i++) {
		sg[i] = band->d[i] < 0;
		wd2 = sg[0] == sg[i] ? wd1 : -wd1;
		wd3 = (band->b[i] * 32640) >> 15;
		bp[i] = value_saturate(wd2 + wd3);
	}
	for (i = 6; i > 0; i--) {
		band->d[i] = band->d[i - 1];
		band->b[i] = bp[i];
	}
	for (i = 2; i > 0; i--) {
		band->r[i] = band->r[i - 1];
		band->p[i] = band->p[i - 1];
		band->a[i] = ap[i];
	}
	wd1 = value_saturate(band->r[1] * 2);
	wd1 = (band->a[1] * wd1) >> 15;
	wd2 = value_saturate(band->r[2] * 2);
	wd2 = (band->a[2] * wd2) >> 15;
	sp = value_saturate(wd1 + wd2);
	band->sz = 0;
	for (i = 1; i < 7; i++) {
		wd1 = value_saturate(band->d[i] * 2);
		band->sz += (band->b[i] * wd1) >> 15;
	}
	band->sz = value_saturate(band->sz);
	band->s = value_saturate(sp + band->sz);
}

static void scale_update(struct g722_band *band, int delta, int maximum,
			 unsigned int exponent_base)
{
	int wd1;
	int wd2;
	int wd3;

	band->nb = ((band->nb * 127) >> 7) + delta;
	if (band->nb < 0)
		band->nb = 0;
	if (band->nb > maximum)
		band->nb = maximum;
	wd1 = (band->nb >> 6) & 31;
	wd2 = (int)exponent_base - (band->nb >> 11);
	wd3 = wd2 < 0 ? log_scale[wd1] * (1 << -wd2) :
		log_scale[wd1] >> wd2;
	band->det = wd3 * 4;
}

static unsigned int lower_encode(struct g722_band *band, int sample)
{
	int difference = value_saturate(sample - band->s);
	int magnitude = difference < 0 ? -difference - 1 : difference;
	unsigned interval;
	unsigned int code;
	unsigned int reduced;
	int reconstructed;

	for (interval = 1; interval < 30; interval++) {
		int threshold = (quantizer_level[interval] * band->det) >> 12;

		if (magnitude < threshold)
			break;
	}
	code = difference < 0 ? lower_code_negative[interval] :
		lower_code_positive[interval];
	reduced = code >> 2;
	reconstructed = (band->det * inverse_low_4[reduced]) >> 15;
	scale_update(band, lower_log_delta[lower_region[reduced]], 18432, 8);
	predictor_update(band, reconstructed);
	return code;
}

static unsigned int higher_encode(struct g722_band *band, int sample)
{
	int difference = value_saturate(sample - band->s);
	int magnitude = difference < 0 ? -difference - 1 : difference;
	int threshold = (564 * band->det) >> 12;
	unsigned interval = magnitude >= threshold ? 2 : 1;
	unsigned int code = difference < 0 ? higher_code_negative[interval] :
		higher_code_positive[interval];
	int reconstructed = (band->det * inverse_high_2[code]) >> 15;

	scale_update(band, higher_log_delta[higher_region[code]], 22528, 10);
	predictor_update(band, reconstructed);
	return code;
}

static void analysis_sample(struct g722_adpcm *adpcm, const s16 *pcm,
			    int *low, int *high)
{
	s32 even = 0;
	s32 odd = 0;
	unsigned int i;

	memmove(adpcm->qmf, adpcm->qmf + 2, 22 * sizeof(adpcm->qmf[0]));
	adpcm->qmf[22] = pcm[0];
	adpcm->qmf[23] = pcm[1];
	for (i = 0; i < 12; i++) {
		even += adpcm->qmf[2 * i] * qmf_coeff[i];
		odd += adpcm->qmf[2 * i + 1] * qmf_coeff[11 - i];
	}
	*low = value_saturate((even + odd) >> 14);
	*high = value_saturate((odd - even) >> 14);
}

static u8 sample_encode(struct g722_adpcm *adpcm, const s16 *pcm)
{
	int low;
	int high;
	unsigned int low_code;
	unsigned int high_code;

	analysis_sample(adpcm, pcm, &low, &high);
	low_code = lower_encode(&adpcm->band[0], low);
	high_code = higher_encode(&adpcm->band[1], high);
	return (u8)(low_code | (high_code << 6));
}

static int lower_decode(struct g722_band *band, unsigned int code)
{
	unsigned int reduced = code >> 2;
	int output_difference = (band->det * inverse_low_6[code]) >> 15;
	int predictor_difference = (band->det * inverse_low_4[reduced]) >> 15;
	int output = value_saturate15(band->s + output_difference);

	scale_update(band, lower_log_delta[lower_region[reduced]], 18432, 8);
	predictor_update(band, predictor_difference);
	return output;
}

static int higher_decode(struct g722_band *band, unsigned int code)
{
	int difference = (band->det * inverse_high_2[code]) >> 15;
	int output = value_saturate15(band->s + difference);

	scale_update(band, higher_log_delta[higher_region[code]], 22528, 10);
	predictor_update(band, difference);
	return output;
}

static void synthesis_sample(struct g722_adpcm *adpcm, int low, int high,
			     s16 *pcm)
{
	s32 first = 0;
	s32 second = 0;
	unsigned int i;

	memmove(adpcm->qmf, adpcm->qmf + 2, 22 * sizeof(adpcm->qmf[0]));
	adpcm->qmf[22] = value_saturate(low + high);
	adpcm->qmf[23] = value_saturate(low - high);
	for (i = 0; i < 12; i++) {
		second += adpcm->qmf[2 * i] * qmf_coeff[i];
		first += adpcm->qmf[2 * i + 1] * qmf_coeff[11 - i];
	}
	pcm[0] = value_saturate(first >> G722_SYNTH_SHIFT);
	pcm[1] = value_saturate(second >> G722_SYNTH_SHIFT);
}

static void sample_decode(struct g722_adpcm *adpcm, u8 code, s16 *pcm)
{
	int low = lower_decode(&adpcm->band[0], code & 0x3f);
	int high = higher_decode(&adpcm->band[1], code >> 6);

	synthesis_sample(adpcm, low, high, pcm);
}

/**
 * g722_encode() - encode wideband samples to G.722 at 64 kbit/s
 * @g: codec state
 * @pcm: two samples at 16000 Hz for each output byte
 * @bytes: number of output bytes
 * @out: takes the G.722 codes
 */
void g722_encode(struct g722 *g, const s16 *pcm, unsigned int bytes, u8 *out)
{
	unsigned int i;

	for (i = 0; i < bytes; i++)
		out[i] = sample_encode(&g->encoder, &pcm[2 * i]);
}

/**
 * g722_decode() - decode G.722 codes at 64 kbit/s to wideband samples
 * @g: codec state
 * @in: G.722 codes
 * @bytes: number of codes
 * @pcm: takes two samples at 16000 Hz for each code
 */
void g722_decode(struct g722 *g, const u8 *in, unsigned int bytes, s16 *pcm)
{
	unsigned int i;

	for (i = 0; i < bytes; i++)
		sample_decode(&g->decoder, in[i], &pcm[2 * i]);
}

/**
 * g722_init() - put the encoder and the decoder into their reset state
 * @g: codec state
 */
void g722_init(struct g722 *g)
{
	adpcm_reset(&g->encoder);
	adpcm_reset(&g->decoder);
}
