// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/aec_post.h>
#include <ucss/aec_tables.h>
#include <ucss/dsp.h>
#include <ucss/string.h>

#define POST_BINS		(AEC_FRAME / 2 + 1)
#define POST_HALF		(AEC_FRAME / 2)
#define POST_OVERLAP		(AEC_FRAME - AEC_POST_BLOCK)
#define POST_Q15_SHIFT		15
#define POST_IFFT_SHIFT		7

#define POST_GATE_ENERGY	(4096ull * 4096ull * AEC_POST_BLOCK)
#define POST_PERIOD_FIRST	20
#define POST_PERIOD_STEP	50
#define POST_PERIOD_MAX		150

#define POST_MAG_SHIFT		8
#define POST_MAG(x)		((s32)((x) * 256.0f))
#define POST_MAG_MAJOR		248
#define POST_MAG_MINOR		96
#define POST_NOISE_START	POST_MAG(328.0f)
#define POST_ETA_SLOW_SHIFT	2
#define POST_ETA_FAST_SHIFT	1
#define POST_FLOOR_TRACK_Q16	6554
#define POST_BAND_LEVEL		POST_MAG(32768.0f)
#define POST_DS_FLOOR		POST_MAG(0.5f)
#define POST_RM_FLOOR		POST_MAG(0.5f)

#define POST_Q8(x)		((s32)((x) * 256.0f))
#define POST_Q8_SHIFT		8
#define POST_Q12(x)		((s32)((x) * 4096.0f))
#define POST_Q12_SHIFT		12
#define POST_Q15(x)		((s32)((x) * 32768.0f))
#define POST_Q15_ONE		32768
#define POST_Q16(x)		((u32)((x) * 65536.0f))
#define POST_Q16_SHIFT		16
#define POST_Q16_ONE		65536u
#define POST_Q31_SHIFT		31

#define POST_DT_ECHO		POST_Q12(1.375f)
#define POST_DT_PHI_MAX		POST_Q12(128.0f)
#define POST_DT_NOISE_SHIFT	1

#define POST_BOOST		POST_Q12(6.0f)
#define POST_FALL		POST_Q12(0.25f)
#define POST_OU_START		POST_Q12(8.0f)
#define POST_BETA_IDLE		POST_Q15(0.9875f)
#define POST_BETA_ACTIVE	POST_Q15(0.875f)
#define POST_FAST_BLOCKS	3

#define POST_RATIO_MAX		POST_Q16(16.0f)
#define POST_GAM_MAX		UINT32_MAX
#define POST_GRID_BASE		896
#define POST_GAIN_STEP_SHIFT	9
#define POST_SMOOTH_PASSES	4

#define POST_CN_EDGE		POST_Q15(0.8116f)
#define POST_PSI_0		POST_Q15(0.7303f)
#define POST_PSI_1		POST_Q15(-0.2489f)
#define POST_PSI_2		POST_Q15(-0.1162f)
#define POST_RNG_SEED		0x2545f491u
#define POST_CN_SHIFT		(POST_Q12_SHIFT + POST_MAG_SHIFT)

struct cpx {
	s32 re;
	s32 im;
};

struct post_params {
	s32 of;
	s32 oi;
	s32 od;
	u32 xi_min;
	s32 tail_decay;
	s32 tail_decay_idle;
	s32 tail_feed;
	s32 weight_high;
	s32 weight_top;
	s32 zeta_idle;
	s32 zeta_talk;
	s32 cn_level;
	bool bands;
};

struct post_band {
	u8 first;
	u8 last;
};

static const struct post_params post_modes[AEC_POST_MODE_NUM] = {
	[AEC_POST_HANDSET] = {
		.of = POST_Q12(1.0625f), .oi = POST_Q12(0.5f), .od = POST_Q12(0.8125f),
		.xi_min = POST_Q16(0.251f),
		.tail_decay = POST_Q15(0.797f), .tail_decay_idle = POST_Q15(0.797f),
		.tail_feed = POST_Q15(0.030f), .weight_high = 2, .weight_top = 5,
		.cn_level = POST_Q12(3.25f),
	},
	[AEC_POST_HEADSET] = {
		.of = POST_Q12(1.1875f), .oi = POST_Q12(0.5f), .od = POST_Q12(0.9375f),
		.xi_min = POST_Q16(0.203f),
		.tail_decay = POST_Q15(0.797f), .tail_decay_idle = POST_Q15(0.797f),
		.tail_feed = POST_Q15(0.030f), .weight_high = 2, .weight_top = 5,
		.cn_level = POST_Q12(3.25f),
	},
	[AEC_POST_HANDSFREE] = {
		.of = POST_Q12(1.3125f), .oi = POST_Q12(0.5625f), .od = POST_Q12(1.1875f),
		.xi_min = POST_Q16(0.148f),
		.tail_decay = POST_Q15(0.821f), .tail_decay_idle = POST_Q15(0.781f),
		.tail_feed = POST_Q15(0.030f), .weight_high = 3, .weight_top = 3,
		.zeta_idle = POST_Q8(2.0f), .zeta_talk = POST_Q8(0.25f), .bands = true,
	},
	[AEC_POST_LOUDSPEAKER] = {
		.of = POST_Q12(1.625f), .oi = POST_Q12(0.5f), .od = POST_Q12(1.375f),
		.xi_min = POST_Q16(0.203f),
		.tail_decay = POST_Q15(0.891f), .tail_decay_idle = POST_Q15(0.891f),
		.tail_feed = POST_Q15(0.030f), .weight_high = 2, .weight_top = 5,
		.cn_level = POST_Q12(8.0f),
	},
};

static const struct post_band post_bands[] = {
	{ 9, 14 }, { 34, 42 }, { 0, 4 },
};

struct aec_post {
	const struct post_params *par;
	s32 tail_decay;
	s16 z_tail[POST_OVERLAP];
	s16 r_tail[POST_OVERLAP];
	s32 t_tail[POST_OVERLAP];
	struct cpx zs[POST_BINS];
	struct cpx rs[POST_BINS];
	s32 zm[POST_BINS];
	s32 rm[POST_BINS];
	s32 em[POST_BINS];
	s32 t[POST_BINS];
	s32 hs[POST_BINS];
	s32 sm[POST_BINS];
	s32 c[POST_BINS];
	s32 smin[POST_BINS];
	s32 nc[POST_BINS];
	s32 nf[POST_BINS];
	s32 tk[POST_BINS];
	u32 xi_p[POST_BINS];
	struct aec_post_flags flags;
	unsigned int period_len;
	unsigned int period_count;
	unsigned int period_index;
	unsigned int dt_run;
	bool first_period;
	bool ng;
	bool dt;
	bool dt_last;
	bool fe_last;
	bool ne_last;
	s32 o_s;
	s32 o_u;
	s32 beta;
	s32 cn_gain;
	u32 rng;
};

static struct aec_post post;

static struct cpx cpx_mul(struct cpx a, s32 wr, s32 wi)
{
	struct cpx r = {
		(s32)((((s64)a.re * wr - (s64)a.im * wi) + (1 << 14)) >> POST_Q15_SHIFT),
		(s32)((((s64)a.re * wi + (s64)a.im * wr) + (1 << 14)) >> POST_Q15_SHIFT),
	};

	return r;
}

static void fft_stage(struct cpx *a, unsigned int len)
{
	unsigned int half = len / 2, step = AEC_FRAME / len, i, m;
	struct cpx u, t;

	for (i = 0; i < POST_HALF; i += len) {
		for (m = 0; m < half; m++) {
			t = cpx_mul(a[i + m + half], aec_cos[m * step],
				    -aec_sin[m * step]);
			u = a[i + m];
			a[i + m].re = u.re + t.re;
			a[i + m].im = u.im + t.im;
			a[i + m + half].re = u.re - t.re;
			a[i + m + half].im = u.im - t.im;
		}
	}
}

static void fft128(struct cpx *a)
{
	unsigned int i, j, len;
	struct cpx tmp;

	for (i = 0; i < POST_HALF; i++) {
		j = aec_bitrev[i];
		if (j <= i)
			continue;
		tmp = a[i];
		a[i] = a[j];
		a[j] = tmp;
	}

	for (len = 2; len <= POST_HALF; len <<= 1)
		fft_stage(a, len);
}

static void rfft256(const s32 *f, struct cpx *x)
{
	struct cpx c[POST_HALF], a, b, o, t;
	unsigned int n, k;

	for (n = 0; n < POST_HALF; n++) {
		c[n].re = f[2 * n];
		c[n].im = f[2 * n + 1];
	}
	fft128(c);

	for (k = 0; k <= POST_HALF; k++) {
		a = c[k % POST_HALF];
		b = c[(POST_HALF - k) % POST_HALF];
		o.re = a.im + b.im;
		o.im = b.re - a.re;
		t = cpx_mul(o, aec_cos[k], -aec_sin[k]);
		x[k].re = (a.re + b.re + t.re) >> 1;
		x[k].im = (a.im - b.im + t.im) >> 1;
	}
}

static void irfft256(const struct cpx *y, s32 *f)
{
	struct cpx c[POST_HALF], a, b, o, t;
	unsigned int n, k;

	for (k = 0; k < POST_HALF; k++) {
		a = y[k];
		b = y[POST_HALF - k];
		o.re = (a.re - b.re) >> 1;
		o.im = (a.im + b.im) >> 1;
		t = cpx_mul(o, aec_cos[k], aec_sin[k]);
		c[k].re = ((a.re + b.re) >> 1) - t.im;
		c[k].im = -(((a.im - b.im) >> 1) + t.re);
	}
	fft128(c);

	for (n = 0; n < POST_HALF; n++) {
		f[2 * n] = (c[n].re + (1 << (POST_IFFT_SHIFT - 1))) >> POST_IFFT_SHIFT;
		f[2 * n + 1] = (-c[n].im + (1 << (POST_IFFT_SHIFT - 1))) >> POST_IFFT_SHIFT;
	}
}

static s32 mag_sat(s64 v)
{
	return v > INT32_MAX ? INT32_MAX : v;
}

static s32 mag(struct cpx v, unsigned int k)
{
	s64 re = v.re < 0 ? -(s64)v.re : v.re;
	s64 im = v.im < 0 ? -(s64)v.im : v.im;

	if (k == 0 || k == POST_HALF)
		return mag_sat(re << POST_MAG_SHIFT);
	if (re > im)
		return mag_sat(POST_MAG_MAJOR * re + POST_MAG_MINOR * im);

	return mag_sat(POST_MAG_MAJOR * im + POST_MAG_MINOR * re);
}

static s32 min32(s32 a, s32 b)
{
	return a < b ? a : b;
}

static s32 max32(s32 a, s32 b)
{
	return a > b ? a : b;
}

static u32 ratio(s32 num, s32 den)
{
	unsigned int spare;
	u32 n = num, d = den;

	if (num <= 0)
		return 0;

	spare = __builtin_clz(n);
	if (spare >= POST_Q16_SHIFT)
		return (n << POST_Q16_SHIFT) / d;

	d >>= POST_Q16_SHIFT - spare;
	if (!d)
		return POST_GAM_MAX;

	return (n << spare) / d;
}

static unsigned int grid_level(u32 r)
{
	unsigned int e = 0;

	while (e < AEC_GAIN_LEVELS - 1 && r > (u32)POST_GRID_BASE << e)
		e++;

	return e;
}

static s32 weight(unsigned int k)
{
	if (k == 0)
		return 2;
	if (k < 64)
		return 1;
	if (k < 115)
		return post.par->weight_high;

	return post.par->weight_top;
}

static void frame_transform(const s16 *tail, const s16 *block, struct cpx *x)
{
	s32 f[AEC_FRAME];
	unsigned int i;

	for (i = 0; i < POST_OVERLAP; i++)
		f[i] = tail[i];
	for (i = 0; i < AEC_POST_BLOCK; i++)
		f[POST_OVERLAP + i] = block[i];
	for (i = 0; i < AEC_FRAME; i++)
		f[i] = (f[i] * aec_window[i] + (1 << 14)) >> POST_Q15_SHIFT;

	rfft256(f, x);
}

/**
 * aec_post_analyse() - gate the noise update and transform one block
 * @z: AEC_POST_BLOCK microphone samples
 * @r: AEC_POST_BLOCK residual samples of the main filter
 * @flags: the activity and path change flags of this block
 *
 * Stages 3 and 9 of the post-filter: the noise update gate, the frames of
 * the microphone and of the residual, and their spectra.
 */
void aec_post_analyse(const s16 *z, const s16 *r,
		      const struct aec_post_flags *flags)
{
	struct cpx e;
	u64 energy = 0;
	unsigned int i, k;

	post.flags = *flags;

	for (i = 0; i < AEC_POST_BLOCK; i++)
		energy += (s64)z[i] * z[i];
	post.ng = !(post.fe_last && post.ne_last) && energy < POST_GATE_ENERGY;
	post.fe_last = flags->fe;
	post.ne_last = flags->ne;

	frame_transform(post.z_tail, z, post.zs);
	frame_transform(post.r_tail, r, post.rs);
	memcpy(post.z_tail, &z[AEC_POST_BLOCK - POST_OVERLAP], sizeof(post.z_tail));
	memcpy(post.r_tail, &r[AEC_POST_BLOCK - POST_OVERLAP], sizeof(post.r_tail));

	for (k = 0; k < POST_BINS; k++) {
		e.re = post.zs[k].re - post.rs[k].re;
		e.im = post.zs[k].im - post.rs[k].im;
		post.zm[k] = mag(post.zs[k], k);
		post.rm[k] = mag(post.rs[k], k);
		post.em[k] = mag(e, k);
	}
}

static void period_next(void)
{
	unsigned int len;

	post.period_count = 0;
	post.first_period = false;
	post.period_index++;

	len = POST_PERIOD_STEP * (post.period_index - 1);
	post.period_len = len < POST_PERIOD_MAX ? len : POST_PERIOD_MAX;
}

static void noise_bin_update(unsigned int k, bool first, bool last)
{
	s32 rm = post.rm[k];
	bool fast = rm > 2 * (s64)post.sm[k] ||
		    max32(post.c[k], rm) < post.sm[k] / 2;

	post.sm[k] += (rm - post.sm[k]) >> (fast ? POST_ETA_FAST_SHIFT :
						   POST_ETA_SLOW_SHIFT);
	if (rm < 2 * (s64)post.c[k])
		post.c[k] += ((s64)(rm - post.c[k]) * POST_FLOOR_TRACK_Q16) >>
			     POST_Q16_SHIFT;
	post.smin[k] = first ? post.sm[k] : min32(post.smin[k], post.sm[k]);
	post.nc[k] = min32(post.nc[k], post.smin[k]);
	if (last) {
		post.c[k] = max32(post.c[k], post.smin[k]);
		post.nc[k] = ((s64)post.nc[k] + post.smin[k]) >> 1;
	}
	post.nf[k] = min32(post.c[k], post.sm[k]);
}

static void noise_update(void)
{
	bool first = post.period_count == 0 && !post.first_period;
	bool last = post.period_count + 1 == post.period_len;
	unsigned int k;

	if (!post.ng)
		return;

	for (k = 0; k < POST_BINS; k++)
		noise_bin_update(k, first, last);

	if (last)
		period_next();
	else
		post.period_count++;
}

static void band_raise(const struct post_band *band, s32 zeta)
{
	s32 peak = 0, raised;
	unsigned int k;

	for (k = band->first; k <= band->last; k++)
		peak = max32(peak, post.em[k]);
	if (peak <= POST_BAND_LEVEL)
		return;

	raised = mag_sat(((s64)peak * zeta) >> POST_Q8_SHIFT);
	for (k = band->first; k < POST_BINS; k++)
		post.em[k] = max32(post.em[k], raised);
}

static void tail_update(void)
{
	const struct post_params *par = post.par;
	unsigned int k;
	s64 tail;

	for (k = 0; par->bands && k < ARRAY_SIZE(post_bands); k++)
		band_raise(&post_bands[k], post.dt ? par->zeta_talk : par->zeta_idle);

	for (k = 0; k < POST_BINS; k++) {
		tail = (s64)post.tail_decay * post.tk[k];
		post.t[k] = mag_sat(post.em[k] + (tail >> POST_Q15_SHIFT));
		post.tk[k] = mag_sat((tail + (s64)par->tail_feed * post.em[k]) >>
				     POST_Q15_SHIFT);
	}
}

static void double_talk_detect(void)
{
	s32 phi = min32(((s64)post.o_s * POST_DT_ECHO) >> POST_Q12_SHIFT,
			POST_DT_PHI_MAX);
	s64 u = 0, w = 0, rest;
	unsigned int k;

	for (k = 1; k < POST_BINS; k++) {
		rest = post.zm[k] - (((s64)phi * post.t[k]) >> POST_Q12_SHIFT);
		if (rest > 0)
			u += rest;
		w += post.nf[k];
	}

	post.dt_last = post.dt;
	post.dt = u > w << POST_DT_NOISE_SHIFT;
	post.dt_run = post.dt ? post.dt_run + 1 : 0;
}

static void schedule_update(void)
{
	const struct aec_post_flags *f = &post.flags;
	const struct post_params *par = post.par;
	s32 o_a = post.o_s;

	if (f->pc)
		o_a = max32(o_a, par->of + POST_BOOST);
	post.o_s = f->fe0 && !post.dt_last ? max32(o_a - POST_FALL, par->of) : o_a;

	if (!f->fe)
		post.o_u = (par->tail_decay * post.o_u +
			    (POST_Q15_ONE - par->tail_decay) * par->oi) >>
			   POST_Q15_SHIFT;
	else if (!post.dt)
		post.o_u = post.o_s;
	else
		post.o_u = post.o_s - (par->of - par->od);

	if (!f->fe || post.dt)
		post.tail_decay = par->tail_decay_idle;
	else if (f->pc || (f->fe0 && !post.dt_last))
		post.tail_decay = par->tail_decay;

	if (f->onset || (post.dt && post.dt_run <= POST_FAST_BLOCKS))
		post.beta = 0;
	else if (!f->fe && !f->ne)
		post.beta = POST_BETA_IDLE;
	else
		post.beta = POST_BETA_ACTIVE;
}

static s32 bin_gain(unsigned int k)
{
	s32 ds = mag_sat((((s64)post.o_u * weight(k) * post.t[k]) >> POST_Q12_SHIFT) +
			 post.nf[k]);
	u32 gam, v, floor, g;
	u64 xi, h;

	if (ds <= 0)
		ds = POST_DS_FLOOR;

	gam = ratio(post.zm[k], ds);
	v = gam > POST_Q16_ONE ? gam - POST_Q16_ONE : 0;
	if (v > POST_RATIO_MAX)
		v = POST_RATIO_MAX;
	xi = ((u64)(POST_Q15_ONE - post.beta) * v + (u64)post.beta * post.xi_p[k]) >>
	     POST_Q15_SHIFT;
	floor = ((u64)post.par->xi_min * ratio(post.nf[k], ds)) >> POST_Q16_SHIFT;
	if (xi < floor)
		xi = floor;
	g = aec_gain[grid_level(xi > POST_RATIO_MAX ? POST_RATIO_MAX : xi)][grid_level(v)];

	xi = ((u64)g * gam) >> AEC_GAIN_SHIFT;
	post.xi_p[k] = xi > POST_RATIO_MAX ? POST_RATIO_MAX : xi;

	h = ((u64)g * ratio(post.zm[k], max32(post.rm[k], POST_RM_FLOOR))) >>
	    AEC_GAIN_SHIFT;

	return h > POST_Q16_ONE ? POST_Q16_ONE : h;
}

static void gain_smooth(s32 *h)
{
	s32 tmp[POST_BINS];
	unsigned int pass, k;

	for (k = 0; k < POST_BINS; k++)
		h[k] >>= POST_GAIN_STEP_SHIFT;

	for (pass = 0; pass < POST_SMOOTH_PASSES; pass++) {
		tmp[0] = 2 * h[1] + 2 * h[0];
		tmp[POST_HALF] = 2 * h[POST_HALF - 1] + 2 * h[POST_HALF];
		for (k = 1; k < POST_HALF; k++)
			tmp[k] = h[k - 1] + 2 * h[k] + h[k + 1];
		memcpy(h, tmp, sizeof(tmp));
	}
}

/**
 * aec_post_gain() - compute the gain of each bin of the current block
 *
 * Stages 10 to 15 of the post-filter: noise floor, echo estimate with its
 * tail, spectral double talk, over-subtraction schedule, gain rule and the
 * smoothing of the gains along frequency.
 */
void aec_post_gain(void)
{
	unsigned int k;

	noise_update();
	tail_update();
	double_talk_detect();
	schedule_update();

	for (k = 0; k < POST_BINS; k++)
		post.hs[k] = bin_gain(k);
	gain_smooth(post.hs);
}

static s32 rng_uniform(void)
{
	post.rng ^= post.rng << 13;
	post.rng ^= post.rng >> 17;
	post.rng ^= post.rng << 5;

	return post.rng;
}

static void noise_bin(struct cpx *q, unsigned int k)
{
	s64 a = ((s64)post.nc[k] * (POST_Q15_ONE - post.hs[k])) >> POST_Q15_SHIFT;
	s32 r = rng_uniform(), im, re;
	s64 s;

	if (k == 0 || k == POST_HALF) {
		re = (a * POST_CN_EDGE) >> POST_Q15_SHIFT;
		q->re = r < 0 ? -re : re;
		q->im = 0;
		return;
	}

	s = r < 0 ? -(s64)r : r;
	im = (s * a) >> POST_Q31_SHIFT;
	re = ((((s64)1 << POST_Q31_SHIFT) - s) * a) >> POST_Q31_SHIFT;
	q->im = rng_uniform() < 0 ? -im : im;
	q->re = rng_uniform() < 0 ? -re : re;
}

static struct cpx noise_at(const struct cpx *q, int k)
{
	struct cpx v;

	if (k < 0) {
		v = q[-k];
		v.im = -v.im;
		return v;
	}
	if (k > POST_HALF) {
		v = q[2 * POST_HALF - k];
		v.im = -v.im;
		return v;
	}

	return q[k];
}

static struct cpx noise_filtered(const struct cpx *q, int k)
{
	struct cpx m1 = noise_at(q, k - 1), p1 = noise_at(q, k + 1);
	struct cpx m2 = noise_at(q, k - 2), p2 = noise_at(q, k + 2);
	struct cpx v = {
		((s64)POST_PSI_0 * q[k].re + (s64)POST_PSI_1 * (m1.re + p1.re) +
		 (s64)POST_PSI_2 * (m2.re + p2.re)) >> POST_Q15_SHIFT,
		((s64)POST_PSI_0 * q[k].im + (s64)POST_PSI_1 * (m1.im + p1.im) +
		 (s64)POST_PSI_2 * (m2.im + p2.im)) >> POST_Q15_SHIFT,
	};

	return v;
}

/**
 * aec_post_synth() - apply the gains and build the output block
 * @out: takes AEC_POST_BLOCK output samples
 *
 * Stages 16 and 17 of the post-filter: gain on the residual spectrum,
 * comfort noise, inverse transform and overlap-add.
 */
void aec_post_synth(s16 *out)
{
	struct cpx q[POST_BINS], y[POST_BINS], n;
	s32 t[AEC_FRAME];
	unsigned int i, k;

	for (k = 0; post.cn_gain > 0 && k < POST_BINS; k++)
		noise_bin(&q[k], k);

	for (k = 0; k < POST_BINS; k++) {
		n = post.cn_gain > 0 ? noise_filtered(q, k) : (struct cpx) { 0 };
		y[k].re = (((s64)post.hs[k] * post.rs[k].re) >> POST_Q15_SHIFT) +
			  (((s64)post.cn_gain * n.re) >> POST_CN_SHIFT);
		y[k].im = (((s64)post.hs[k] * post.rs[k].im) >> POST_Q15_SHIFT) +
			  (((s64)post.cn_gain * n.im) >> POST_CN_SHIFT);
	}
	y[0].im = 0;
	y[POST_HALF].im = 0;

	irfft256(y, t);

	for (i = 0; i < POST_OVERLAP; i++)
		out[i] = dsp_clamp(t[i] + post.t_tail[i], INT16_MIN, INT16_MAX);
	for (; i < AEC_POST_BLOCK; i++)
		out[i] = dsp_clamp(t[i], INT16_MIN, INT16_MAX);
	memcpy(post.t_tail, &t[AEC_POST_BLOCK], sizeof(post.t_tail));
}

/**
 * aec_post_reset() - put the post-filter into its start state
 * @mode: the audio mode whose values the post-filter takes
 */
void aec_post_reset(enum aec_post_mode mode)
{
	const struct post_params *par = &post_modes[mode];
	unsigned int k;

	memset(&post, 0, sizeof(post));
	post.par = par;
	post.tail_decay = par->tail_decay;

	for (k = 0; k < POST_BINS; k++) {
		post.sm[k] = POST_NOISE_START;
		post.c[k] = POST_NOISE_START;
		post.smin[k] = POST_NOISE_START;
		post.nc[k] = POST_NOISE_START;
	}

	post.period_len = POST_PERIOD_FIRST;
	post.period_index = 1;
	post.first_period = true;
	post.o_s = par->of + POST_BOOST;
	post.o_u = POST_OU_START;
	post.rng = POST_RNG_SEED;
	post.cn_gain = ((u64)par->cn_level *
			aec_gain[grid_level(par->xi_min)][grid_level(par->xi_min)]) >>
		       AEC_GAIN_SHIFT;
}
