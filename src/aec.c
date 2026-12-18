// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/aec.h>
#include <ucss/aec_post.h>
#include <ucss/dsp.h>
#include <ucss/event.h>
#include <ucss/fifo.h>
#include <ucss/log.h>
#include <ucss/string.h>
#include <ucss/time.h>

#define AEC_BLOCK		160
#define AEC_FIFO		320
#define AEC_PREFILL		(AEC_BLOCK + 160)
#define AEC_SLICE		16
#define AEC_TAPS		400
#define AEC_SHADOW_TAPS		48
#define AEC_Y_SHIFT		12
#define AEC_DELTA_SHIFT		29
#define AEC_MU_Q15		8192
#define AEC_TE_SHIFT		8
#define AEC_SHADOW_TE_SHIFT	5
#define AEC_DMIN		8388608ll
#define AEC_SHADOW_DMIN		(13400000ll / 4)
#define AEC_RESIDUAL_MAX	32768
#define AEC_PREEMPH_Q15		31873
#define AEC_Q15_SHIFT		15
#define AEC_U_MAX		65536
#define AEC_DC_POLE_Q15		32125
#define AEC_DC_SHIFT		16
#define AEC_COEF_SUM_SHIFT	8
#define AEC_COEF_SUM_SCALE	(1.0f / 1099511627776.0f)
#define AEC_RHO_MAX		262144.0f

#define AEC_ENV_STEP		6
#define AEC_ENV_ACTIVE		14
#define AEC_ENV_MAG_MAX		16383.5f
#define AEC_ENV_DECAY		0.980f
#define AEC_ENV_ATTACK		0.700f
#define AEC_ENV_SCALE_X		0.5f
#define AEC_ENV_SCALE_Z		0.9f
#define AEC_ENV_MARGIN		49.5f
#define AEC_ENV_BG_RISE		0.125f
#define AEC_ENV_BG_MAX		1024.0f

#define AEC_POWER_SMOOTH	0.24f
#define AEC_THETA		0.625f
#define AEC_KAPPA		1.05f
#define AEC_CAP			64.0f
#define AEC_L0_SQ		1.0f
#define AEC_FAST		0.25f
#define AEC_SLOW		0.01f
#define AEC_HANGOVER		100

#define AEC_LOG_BLOCKS		1000
#define AEC_DB_Q		8
#define AEC_DB_NUM		30103
#define AEC_DB_DEN		(1000 << AEC_DB_Q)

enum aec_stage {
	AEC_STAGE_IDLE,
	AEC_STAGE_FILTER,
	AEC_STAGE_ANALYSE,
	AEC_STAGE_GAIN,
	AEC_STAGE_SYNTH,
};

struct aec_nlms {
	s32 *h;
	unsigned int taps;
	unsigned int te_shift;
	s64 dmin;
	s64 wn;
	s64 sx;
	s64 pe;
	s32 delta;
};

struct aec_env {
	float env;
	float bg;
};

struct aec_dc {
	s32 x_last;
	s64 y_q16;
};

struct aec_stats {
	u32 blocks;
	u32 overruns;
	u32 underruns;
	u32 path_changes;
	u32 fe_blocks;
	u32 us_max;
	u64 x_energy;
	u64 z_energy;
	u64 r_energy;
	u64 o_energy;
};

struct aec_path {
	s32 h[AEC_TAPS];
	s32 hs[AEC_SHADOW_TAPS];
	float rho_t;
	float w;
};

struct aec {
	struct fifo mic;
	struct fifo ref;
	struct fifo out;
	s16 x[AEC_TAPS + AEC_BLOCK];
	s16 xs[AEC_SHADOW_TAPS + AEC_BLOCK];
	s16 z[AEC_BLOCK];
	s16 zp[AEC_BLOCK];
	s16 r[AEC_BLOCK];
	unsigned int pos;
	enum aec_stage stage;
	struct aec_post_flags flags;
	s16 send[AEC_BLOCK];
	u32 start;
	u64 jm;
	u64 js;
	u64 ze;
	struct aec_nlms main;
	struct aec_nlms shadow;
	struct aec_env env_x;
	struct aec_env env_z;
	s32 x_last;
	s32 z_last;
	s32 u;
	struct aec_dc dc_x;
	struct aec_dc dc_z;
	float pm;
	float ps;
	unsigned int hang;
	bool fe0;
	bool fe;
	bool ne;
	bool onset;
	bool pc;
	struct aec_stats stats;
};

static struct aec aec;
static struct aec_path aec_path;
static enum aec_post_mode aec_mode;
static bool aec_adapt = true;

/**
 * aec_push() - hand the samples of one frame tick to the canceller
 * @mic: AEC_TICK_SAMPLES microphone samples at AEC_RATE
 * @ref: AEC_TICK_SAMPLES samples of the ear signal at AEC_RATE
 *
 * Runs in FIQ mode. Drops both inputs of a tick if their FIFOs are full, so
 * the two stay aligned.
 */
void aec_push(const s16 *mic, const s16 *ref)
{
	unsigned int i;

	if (fifo_level(&aec.mic) + AEC_TICK_SAMPLES > AEC_FIFO) {
		aec.stats.overruns++;
		return;
	}

	for (i = 0; i < AEC_TICK_SAMPLES; i++) {
		fifo_poke(&aec.mic, i, mic[i]);
		fifo_poke(&aec.ref, i, ref[i]);
	}
	fifo_commit(&aec.mic, AEC_TICK_SAMPLES);
	fifo_commit(&aec.ref, AEC_TICK_SAMPLES);

	if (fifo_level(&aec.mic) >= AEC_BLOCK)
		event_post(EVENT_AEC);
}

/**
 * aec_pop() - take the send samples of one frame tick from the canceller
 * @out: takes AEC_TICK_SAMPLES samples at AEC_RATE
 *
 * Runs in FIQ mode. An empty FIFO gives silence.
 */
void aec_pop(s16 *out)
{
	unsigned int i;

	if (fifo_level(&aec.out) < AEC_TICK_SAMPLES) {
		memset(out, 0, AEC_TICK_SAMPLES * sizeof(*out));
		aec.stats.underruns++;
		return;
	}

	for (i = 0; i < AEC_TICK_SAMPLES; i++)
		out[i] = fifo_peek(&aec.out, i);
	fifo_drop(&aec.out, AEC_TICK_SAMPLES);
}

static s16 dc_block(struct aec_dc *f, s32 x)
{
	f->y_q16 = ((s64)(x - f->x_last) << AEC_DC_SHIFT) +
		   ((f->y_q16 * AEC_DC_POLE_Q15) >> AEC_Q15_SHIFT);
	f->x_last = x;

	return dsp_clamp((s32)(f->y_q16 >> AEC_DC_SHIFT), INT16_MIN, INT16_MAX);
}

static s32 nlms_sample(struct aec_nlms *f, const s16 *x, s32 z)
{
	s32 delta = f->delta;
	s32 *h = f->h;
	s32 acc = 0;
	s32 hm, y, r;
	s64 d, d2, step;
	int m, taps = f->taps;
	s32 newer = x[0], older;

#pragma GCC unroll 4
	for (m = 0; m < taps; m++) {
		older = x[-1 - m];
		hm = dsp_qadd(h[m], dsp_smulwb(delta, older));
		h[m] = hm;
		acc = dsp_smlawb(hm, newer, acc);
		newer = older;
	}

	y = (acc + (1 << (AEC_Y_SHIFT - 1))) >> AEC_Y_SHIFT;
	r = dsp_clamp(z - y, -AEC_RESIDUAL_MAX, AEC_RESIDUAL_MAX - 1);

	f->sx += (s32)x[0] * x[0] - (s32)x[-taps] * x[-taps];
	f->pe += (s64)r * r - (f->pe >> f->te_shift);

	d = f->sx;
	d2 = f->wn * (f->pe >> f->te_shift);
	if (d2 > d)
		d = d2;
	if (d < f->dmin)
		d = f->dmin;

	step = ((s64)AEC_MU_Q15 * r << AEC_DELTA_SHIFT) / d;
	if (step > INT32_MAX)
		step = INT32_MAX;
	if (step < -INT32_MAX)
		step = -INT32_MAX;
	f->delta = aec_adapt ? step : 0;

	return r;
}

static unsigned int env_count(struct aec_env *e, const s16 *b, float scale)
{
	unsigned int i, n = 0;
	float mag;

	for (i = 0; i < AEC_BLOCK; i += AEC_ENV_STEP) {
		mag = b[i] < 0 ? -(float)b[i] : (float)b[i];
		if (mag > AEC_ENV_MAG_MAX)
			mag = AEC_ENV_MAG_MAX;

		if (e->env >= mag)
			e->env *= AEC_ENV_DECAY;
		else
			e->env = mag + AEC_ENV_ATTACK * (e->env - mag);

		if (scale * e->env - e->bg > AEC_ENV_MARGIN)
			n++;

		e->bg += AEC_ENV_BG_RISE;
		if (e->bg > AEC_ENV_BG_MAX)
			e->bg = AEC_ENV_BG_MAX;
		if (e->bg > e->env)
			e->bg = e->env;
	}

	return n;
}

static void aec_activity(void)
{
	bool fe0_last = aec.fe0;

	aec.fe0 = env_count(&aec.env_x, &aec.x[AEC_TAPS], AEC_ENV_SCALE_X) >=
		  AEC_ENV_ACTIVE;
	aec.ne = env_count(&aec.env_z, aec.z, AEC_ENV_SCALE_Z) >=
		 AEC_ENV_ACTIVE;
	aec.onset = aec.fe0 && !fe0_last;
	aec.fe = aec.fe0;
}

static float coef_rho(const s32 *h, unsigned int taps)
{
	unsigned int m;
	u64 sum = 0;
	s32 v;
	float s;

	for (m = 0; m < taps; m++) {
		v = h[m] >> AEC_COEF_SUM_SHIFT;
		sum += (s64)v * v;
	}

	s = (float)sum * AEC_COEF_SUM_SCALE;
	if (s * AEC_RHO_MAX <= 1.0f)
		return AEC_RHO_MAX;

	return 1.0f / s;
}

static void aec_control(u64 jm_sum, u64 js_sum)
{
	float jm = (float)jm_sum / AEC_BLOCK;
	float js = (float)js_sum / AEC_BLOCK;
	float rho, rho_s, target, cap;

	if (!aec_adapt) {
		aec.pc = false;
		return;
	}

	aec.pm += AEC_POWER_SMOOTH * (jm - aec.pm);
	if (aec.fe0) {
		aec.ps += AEC_POWER_SMOOTH * (js - aec.ps);
		if (aec.ps > aec.pm)
			aec.ps = aec.pm;
	} else {
		aec.ps = aec.pm;
	}

	rho = coef_rho(aec_path.h, AEC_TAPS);
	rho_s = coef_rho(aec_path.hs, AEC_SHADOW_TAPS);
	aec.pc = aec.ps < AEC_THETA * aec.pm;

	if (aec.pc) {
		aec_path.rho_t += AEC_FAST * (rho_s - aec_path.rho_t);
		target = rho < aec_path.rho_t ? rho : aec_path.rho_t;
		aec_path.w += AEC_FAST * (target - aec_path.w);
		aec.stats.path_changes++;
	} else {
		aec_path.rho_t += AEC_SLOW * (rho - aec_path.rho_t);
		cap = AEC_CAP * aec_path.rho_t;
		if (aec.fe0)
			aec_path.w = AEC_KAPPA * aec_path.w > cap ?
				     cap : AEC_KAPPA * aec_path.w;
	}

	aec.main.wn = (s64)(AEC_TAPS * aec_path.w + 0.5f);
}

static void aec_hangover(void)
{
	if (aec.fe0) {
		aec.hang = AEC_HANGOVER;
		return;
	}

	if (aec.hang) {
		aec.hang--;
		aec.fe = true;
	}
}

static s32 log2_q(u64 v)
{
	int msb = 63 - __builtin_clzll(v);
	u64 mant;

	mant = msb >= AEC_DB_Q ? v >> (msb - AEC_DB_Q) : v << (AEC_DB_Q - msb);

	return (msb << AEC_DB_Q) | (mant & ((1 << AEC_DB_Q) - 1));
}

static s32 db_tenths(u64 num, u64 den)
{
	if (!num || !den)
		return 0;

	return (s64)(log2_q(num) - log2_q(den)) * AEC_DB_NUM / AEC_DB_DEN;
}

static void aec_stats_log(void)
{
	struct aec_stats *st = &aec.stats;

	log_printf("aec: %u blocks, erl %d erle %d linear %d (0.1 dB) in %u far-end blocks, %u path changes, w %u, rho_t %u, %u us max, %u overruns, %u underruns\n",
		   st->blocks, db_tenths(st->x_energy, st->z_energy),
		   db_tenths(st->z_energy, st->o_energy),
		   db_tenths(st->z_energy, st->r_energy),
		   st->fe_blocks, st->path_changes, (u32)aec_path.w,
		   (u32)aec_path.rho_t, st->us_max, st->overruns, st->underruns);

	st->fe_blocks = 0;
	st->x_energy = 0;
	st->z_energy = 0;
	st->r_energy = 0;
	st->o_energy = 0;
	st->us_max = 0;
}

static void aec_block_start(void)
{
	unsigned int i;
	s32 xv, zv;

	for (i = 0; i < AEC_BLOCK; i++) {
		aec.z[i] = dc_block(&aec.dc_z, fifo_peek(&aec.mic, i));
		aec.x[AEC_TAPS + i] = dc_block(&aec.dc_x, fifo_peek(&aec.ref, i));
	}
	fifo_drop(&aec.mic, AEC_BLOCK);
	fifo_drop(&aec.ref, AEC_BLOCK);

	aec_activity();

	for (i = 0; i < AEC_BLOCK; i++) {
		xv = aec.x[AEC_TAPS + i];
		zv = aec.z[i];
		aec.xs[AEC_SHADOW_TAPS + i] = dsp_clamp(
			(xv - ((AEC_PREEMPH_Q15 * aec.x_last) >> AEC_Q15_SHIFT)) >> 1,
			INT16_MIN, INT16_MAX);
		aec.zp[i] = dsp_clamp(
			(zv - ((AEC_PREEMPH_Q15 * aec.z_last) >> AEC_Q15_SHIFT)) >> 1,
			INT16_MIN, INT16_MAX);
		aec.x_last = xv;
		aec.z_last = zv;
	}

	aec.pos = 0;
	aec.jm = 0;
	aec.js = 0;
	aec.ze = 0;
}

static void aec_block_slice(void)
{
	unsigned int i, end = aec.pos + AEC_SLICE;
	s32 r, rs;

	for (i = aec.pos; i < end; i++) {
		r = nlms_sample(&aec.main, &aec.x[AEC_TAPS + i], aec.z[i]);
		aec.jm += (s64)r * r;
		aec.ze += (s64)aec.z[i] * aec.z[i];
		aec.r[i] = r;

		rs = nlms_sample(&aec.shadow, &aec.xs[AEC_SHADOW_TAPS + i], aec.zp[i]);
		aec.u = dsp_clamp(((s64)AEC_PREEMPH_Q15 * aec.u >> AEC_Q15_SHIFT) +
				  2 * rs, -AEC_U_MAX, AEC_U_MAX);
		aec.js += (s64)aec.u * aec.u;
	}

	aec.pos = end;
}

static void aec_block_linear_end(void)
{
	struct aec_post_flags flags = {
		.fe0 = aec.fe0,
		.ne = aec.ne,
		.onset = aec.onset,
	};

	aec_control(aec.jm, aec.js);
	aec_hangover();
	flags.fe = aec.fe;
	flags.pc = aec.pc;

	memmove(aec.x, &aec.x[AEC_BLOCK], AEC_TAPS * sizeof(aec.x[0]));
	memmove(aec.xs, &aec.xs[AEC_BLOCK], AEC_SHADOW_TAPS * sizeof(aec.xs[0]));

	aec.flags = flags;
}

static void aec_block_output(void)
{
	unsigned int i;
	u64 oe = 0, xe = 0;
	u32 us;

	for (i = 0; i < AEC_BLOCK; i++) {
		fifo_poke(&aec.out, i, aec.send[i]);
		oe += (s64)aec.send[i] * aec.send[i];
		xe += (s64)aec.x[AEC_TAPS - AEC_BLOCK + i] *
		      aec.x[AEC_TAPS - AEC_BLOCK + i];
	}
	fifo_commit(&aec.out, AEC_BLOCK);

	if (aec.fe0) {
		aec.stats.fe_blocks++;
		aec.stats.x_energy += xe;
		aec.stats.z_energy += aec.ze;
		aec.stats.r_energy += aec.jm;
		aec.stats.o_energy += oe;
	}

	us = time_us() - aec.start;
	if (us > aec.stats.us_max)
		aec.stats.us_max = us;
	if (++aec.stats.blocks % AEC_LOG_BLOCKS == 0)
		aec_stats_log();
}

static bool aec_block_ready(void)
{
	return fifo_level(&aec.mic) >= AEC_BLOCK &&
	       AEC_FIFO - fifo_level(&aec.out) >= AEC_BLOCK;
}

static void aec_event(void *arg)
{
	(void)arg;

	switch (aec.stage) {
	case AEC_STAGE_IDLE:
		if (!aec_block_ready())
			return;
		aec.start = time_us();
		aec_block_start();
		aec.stage = AEC_STAGE_FILTER;
		break;
	case AEC_STAGE_FILTER:
		aec_block_slice();
		if (aec.pos < AEC_BLOCK)
			break;
		aec_block_linear_end();
		aec.stage = AEC_STAGE_ANALYSE;
		break;
	case AEC_STAGE_ANALYSE:
		aec_post_analyse(aec.z, aec.r, &aec.flags);
		aec.stage = AEC_STAGE_GAIN;
		break;
	case AEC_STAGE_GAIN:
		aec_post_gain();
		aec.stage = AEC_STAGE_SYNTH;
		break;
	case AEC_STAGE_SYNTH:
		aec_post_synth(aec.send);
		aec_block_output();
		aec.stage = AEC_STAGE_IDLE;
		break;
	}

	if (aec.stage != AEC_STAGE_IDLE || aec_block_ready())
		event_post(EVENT_AEC);
}

static void nlms_init(struct aec_nlms *f, s32 *h, unsigned int taps,
		      unsigned int te_shift, s64 dmin, float w)
{
	f->h = h;
	f->taps = taps;
	f->te_shift = te_shift;
	f->dmin = dmin;
	f->wn = (s64)(taps * w + 0.5f);
}

/**
 * aec_restart() - start the signal path again and keep the echo path model
 *
 * The caller masks FIQ. The output FIFO starts with AEC_PREFILL samples of
 * silence: the collection of one block plus the time that its processing
 * may take.
 */
void aec_restart(void)
{
	memset(&aec, 0, sizeof(aec));

	nlms_init(&aec.main, aec_path.h, AEC_TAPS, AEC_TE_SHIFT, AEC_DMIN,
		  aec_path.w);
	nlms_init(&aec.shadow, aec_path.hs, AEC_SHADOW_TAPS, AEC_SHADOW_TE_SHIFT,
		  AEC_SHADOW_DMIN, AEC_L0_SQ);
	aec.hang = AEC_HANGOVER;
	aec.fe = true;
	aec.out.wr = AEC_PREFILL;
	aec_post_reset(aec_mode);
}

/**
 * aec_reset() - put the canceller into its start state
 *
 * The caller masks FIQ. The echo path model starts empty.
 */
void aec_reset(void)
{
	memset(&aec_path, 0, sizeof(aec_path));
	aec_path.rho_t = AEC_L0_SQ;
	aec_path.w = AEC_L0_SQ;
	aec_restart();
}

/**
 * aec_adapt_set() - allow or stop the adaptation of the echo path model
 * @on: false while the reference is a signal that cannot train the model,
 *	such as a single tone
 *
 * The canceller still removes the echo with the model it holds.
 */
void aec_adapt_set(bool on)
{
	aec_adapt = on;
}

/**
 * aec_mode_set() - select the audio mode whose values the canceller takes
 * @mode: the audio mode
 *
 * The caller masks FIQ. A change of the mode puts the canceller into its
 * start state.
 */
void aec_mode_set(enum aec_post_mode mode)
{
	if (mode == aec_mode)
		return;

	aec_mode = mode;
	aec_reset();
}

/**
 * aec_init() - register the block processing of the echo canceller
 */
void aec_init(void)
{
	aec_reset();
	event_register(EVENT_AEC, aec_event, NULL);
}
