// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/drc.h>
#include <ucss/drc_tables.h>
#include <ucss/dsp.h>
#include <ucss/string.h>

#define DRC_DB(db)		((s32)((db) * 256))
#define DRC_SLOPE(s)		((s32)((s) * 4096))
#define DRC_GAIN(g)		((u32)((g) * 4096))
#define DRC_LEVEL(l)		((u32)((l) * 2147483648.0))
#define DRC_SERVO(g)		((s32)((g) * 134217728.0))
#define DRC_SERVO_SHIFT		27
#define DRC_SERVO_ONE		DRC_SERVO(1.0)
#define DRC_SERVO_LEVEL_SHIFT	29
#define DRC_SERVO_LEVEL_DB	DRC_DB(12.0412)
#define DRC_COEFF_SHIFT		16
#define DRC_LEVEL_ONE_SHIFT	31
#define DRC_ENVELOPE_FAST_Q16	2019
#define DRC_ENVELOPE_SLOW_Q16	102
#define DRC_MEAN_Q16		408
#define DRC_NOISE_RISE_SHIFT	11
#define DRC_NOISE_MAX		DRC_LEVEL(0.0493)
#define DRC_NOISE_MIN		DRC_LEVEL(0.000671)
#define DRC_SPEECH_RATIO_Q16	23252
#define DRC_MEAN_RESET_Q16	39040
#define DRC_SPEECH_Q32		349525
#define DRC_RETURN_Q32		58254
#define DRC_SLOW_SHIFT		32
#define DRC_RUN_FALL		1280
#define DRC_RUN_STORE		6400
#define DRC_RUN_RETURN		12800
#define DRC_RUN_MAX		(1 << 20)
#define DRC_LOOP_UP_Q16		13107
#define DRC_LOOP_DOWN_SHIFT	1
#define DRC_PAUSE_FACTOR_Q16	19661
#define DRC_SLOPE_SHIFT		12
#define DRC_GAIN_SHIFT		12
#define DRC_Q15_SHIFT		15
#define DRC_LEVEL_SHIFT		16
#define DRC_DB_SHIFT		8
#define DRC_GAMMA_SHIFT		16
#define DRC_DB_FLOOR		DRC_DB(-320)
#define DRC_LEVEL_TOP_BIT	31
#define DRC_LOG2_ONE		4096
#define DRC_LOG2_INDEX_SHIFT	25
#define DRC_LOG2_REST_SHIFT	17
#define DRC_LOG2_REST_MASK	0xff
#define DRC_DB_PER_LOG2_Q12	24660
#define DRC_STEPS_PER_DB_Q10	10885
#define DRC_STEPS_SHIFT		26
#define DRC_ATTACK_SHIFT	3
#define DRC_RELEASE_Q16		408
#define DRC_ZONES		5
#define DRC_ZONE_LIMIT		1
#define DRC_ZONE_COMPRESS	2
#define DRC_ZONE_EXPAND		3
#define DRC_ZONE_GATE		4

struct drc_curve {
	s32 limit;
	s32 compress;
	s32 expand;
	s32 gate;
	s32 slope_limit;
	s32 slope_compress;
	s32 slope_expand;
	s32 slope_gate;
	u32 makeup_wide;
	u32 makeup_narrow;
	u32 target;
	s32 servo_max;
};

static const struct drc_curve drc_curves[DRC_TYPE_NUM] = {
	[DRC_EAR] = {
		.limit = DRC_DB(-15.0), .compress = DRC_DB(-20.0),
		.expand = DRC_DB(-60.0), .gate = DRC_DB(-320.0),
		.slope_limit = DRC_SLOPE(1 / 20.1 - 1),
		.slope_expand = DRC_SLOPE(1.5 - 1),
		.makeup_wide = DRC_GAIN(2.1257), .makeup_narrow = DRC_GAIN(1.2503),
	},
	[DRC_EAR_SPEAKER] = {
		.limit = DRC_DB(-15.0), .compress = DRC_DB(-20.0),
		.expand = DRC_DB(-40.0), .gate = DRC_DB(-15.0),
		.slope_limit = DRC_SLOPE(1 / 20.1 - 1),
		.makeup_wide = DRC_GAIN(1.0), .makeup_narrow = DRC_GAIN(1.0),
	},
	[DRC_LOUDSPEAKER] = {
		.limit = DRC_DB(-8.99), .compress = DRC_DB(-15.0),
		.expand = DRC_DB(-40.0), .gate = DRC_DB(-60.0),
		.slope_limit = DRC_SLOPE(1 / 20.1 - 1),
		.slope_compress = DRC_SLOPE(1 / 2.0 - 1),
		.makeup_wide = DRC_GAIN(3.1623), .makeup_narrow = DRC_GAIN(3.1623),
		.target = DRC_LEVEL(0.15578), .servo_max = DRC_SERVO(1.9953),
	},
	[DRC_LOUDSPEAKER_HANDSET] = {
		.limit = DRC_DB(-8.99), .compress = DRC_DB(-15.0),
		.expand = DRC_DB(-40.0), .gate = DRC_DB(-60.0),
		.slope_limit = DRC_SLOPE(1 / 20.1 - 1),
		.slope_compress = DRC_SLOPE(1 / 2.0 - 1),
		.makeup_wide = DRC_GAIN(1.9953), .makeup_narrow = DRC_GAIN(1.9953),
		.target = DRC_LEVEL(0.15578), .servo_max = DRC_SERVO(1.9953),
	},
	[DRC_LOUDSPEAKER_HEADSET] = {
		.limit = DRC_DB(-8.99), .compress = DRC_DB(-15.0),
		.expand = DRC_DB(-40.0), .gate = DRC_DB(-60.0),
		.slope_limit = DRC_SLOPE(1 / 20.1 - 1),
		.slope_compress = DRC_SLOPE(1 / 2.0 - 1),
		.makeup_wide = DRC_GAIN(1.9953), .makeup_narrow = DRC_GAIN(1.9953),
		.servo_max = DRC_SERVO(1.0),
	},
	[DRC_SEND_HANDSFREE] = {
		.limit = DRC_DB(-6.0), .compress = DRC_DB(-22.5),
		.expand = DRC_DB(-40.0), .gate = DRC_DB(-55.0),
		.slope_limit = DRC_SLOPE(1 / 6.65 - 1),
		.makeup_wide = DRC_GAIN(1.0), .makeup_narrow = DRC_GAIN(1.9953),
		.target = DRC_LEVEL(0.08760), .servo_max = DRC_SERVO(3.9811),
	},
};

static const u16 drc_attack[DRC_ZONES] = { 1363, 1363, 1363, 20, 20 };
static const u16 drc_release[DRC_ZONES] = { 136, 136, 136, 20, 20 };

static s32 level_db(u32 level)
{
	u32 norm, index, rest;
	s32 log2;
	int msb;

	if (!level)
		return DRC_DB_FLOOR;

	msb = DRC_LEVEL_TOP_BIT - __builtin_clz(level);
	norm = level << (DRC_LEVEL_TOP_BIT - msb);
	index = (norm >> DRC_LOG2_INDEX_SHIFT) & (DRC_TABLE_STEPS - 1);
	rest = (norm >> DRC_LOG2_REST_SHIFT) & DRC_LOG2_REST_MASK;
	log2 = (msb - DRC_LEVEL_TOP_BIT) * DRC_LOG2_ONE + drc_log2[index] +
	       (((drc_log2[index + 1] - drc_log2[index]) * (s32)rest) >> 8);

	return ((s64)log2 * DRC_DB_PER_LOG2_Q12) >> 16;
}

static s32 curve_gain(struct drc *drc, s32 x)
{
	const struct drc_curve *c = drc->curve;
	s32 g;

	if (x >= c->limit) {
		drc->zone = DRC_ZONE_LIMIT;
		return ((c->slope_compress * (c->limit - c->compress)) +
			(c->slope_limit * (x - c->limit))) >> DRC_SLOPE_SHIFT;
	}
	if (x >= c->compress) {
		drc->zone = DRC_ZONE_COMPRESS;
		return (c->slope_compress * (x - c->compress)) >> DRC_SLOPE_SHIFT;
	}
	if (x < c->expand && x >= c->gate) {
		drc->zone = DRC_ZONE_EXPAND;
		return (c->slope_expand * (x - c->expand)) >> DRC_SLOPE_SHIFT;
	}
	if (x >= c->gate)
		return 0;

	drc->zone = DRC_ZONE_GATE;
	g = ((c->slope_expand * (c->gate - c->expand)) +
	     (c->slope_gate * (x - c->gate))) >> DRC_SLOPE_SHIFT;

	return g < DRC_DB_FLOOR ? DRC_DB_FLOOR : g;
}

static u32 gamma_gain(s32 gamma)
{
	u32 steps, shift;

	if (gamma >= 0)
		return 1 << DRC_Q15_SHIFT;

	steps = ((s64)-gamma * DRC_STEPS_PER_DB_Q10) >> DRC_STEPS_SHIFT;
	shift = steps / DRC_TABLE_STEPS;
	if (shift > DRC_Q15_SHIFT)
		return 0;

	return drc_exp2[steps % DRC_TABLE_STEPS] >> shift;
}

static bool servo_levels(struct drc_servo *v, u32 mag)
{
	bool rising = mag >= v->envelope;
	u32 coeff = (v->run > 0) == rising ? DRC_ENVELOPE_FAST_Q16 :
					     DRC_ENVELOPE_SLOW_Q16;
	u32 noise = v->noise;

	v->envelope += (((s64)mag - v->envelope) * coeff) >> DRC_COEFF_SHIFT;
	if (rising) {
		v->mean += (((s64)v->envelope - v->mean) * DRC_MEAN_Q16) >>
			   DRC_COEFF_SHIFT;
		noise += v->noise_step;
	}
	if (v->mean < noise) {
		noise = v->mean;
		v->noise_step = v->mean >> DRC_NOISE_RISE_SHIFT;
	}
	if (noise > DRC_NOISE_MAX)
		noise = DRC_NOISE_MAX;
	v->noise = noise < DRC_NOISE_MIN ? DRC_NOISE_MIN : noise;

	return (((u64)v->mean * DRC_SPEECH_RATIO_Q16) >> DRC_COEFF_SHIFT) > v->noise;
}

static void servo_run_count(struct drc_servo *v, bool speech)
{
	s64 pause;

	if (speech) {
		v->run = v->run < 0 ? 0 : v->run + (v->run < DRC_RUN_MAX);
		if ((((u64)v->envelope * DRC_MEAN_RESET_Q16) >> DRC_COEFF_SHIFT) < v->noise)
			v->mean = v->envelope;
		return;
	}

	if (v->run > DRC_RUN_STORE) {
		pause = ((s64)v->gain * DRC_PAUSE_FACTOR_Q16) >> DRC_COEFF_SHIFT;
		v->speech_held = v->speech;
		v->pause_gain = pause > DRC_SERVO_ONE ? pause : DRC_SERVO_ONE;
	}
	v->run = v->run > 0 ? 0 : v->run - (v->run > -DRC_RUN_MAX);
}

static void servo_speech_level(struct drc_servo *v)
{
	s64 diff = (s64)v->mean - v->speech;

	if (v->run > 0 && (diff > 0 || v->run > DRC_RUN_FALL))
		v->speech += (diff * DRC_SPEECH_Q32) >> DRC_SLOW_SHIFT;
	if (v->run < -DRC_RUN_RETURN && v->speech_held > v->speech)
		v->speech += (((s64)v->speech_held - v->speech) * DRC_RETURN_Q32) >>
			     DRC_SLOW_SHIFT;
}

static void servo_gain(struct drc_servo *v, const struct drc_curve *c)
{
	s64 error = (s64)c->target - (s64)(((u64)v->speech * v->gain) >> DRC_SERVO_SHIFT);
	s64 gain = v->gain;
	s64 step = (gain * error) >> DRC_LEVEL_ONE_SHIFT;

	if (error <= 0)
		gain += step >> DRC_LOOP_DOWN_SHIFT;
	else if (v->run >= 0)
		gain += (step * DRC_LOOP_UP_Q16) >> DRC_COEFF_SHIFT;
	else if (gain > v->pause_gain)
		gain += ((v->pause_gain - gain) * DRC_RETURN_Q32) >> DRC_SLOW_SHIFT;

	if (gain > c->servo_max)
		gain = c->servo_max;
	v->gain = gain < DRC_SERVO_ONE ? DRC_SERVO_ONE : gain;
}

static s32 servo_level_db(struct drc *drc, u32 mag)
{
	struct drc_servo *v = &drc->servo;

	servo_run_count(v, servo_levels(v, mag));
	servo_speech_level(v);
	servo_gain(v, drc->curve);

	return level_db(((u64)drc->level * v->gain) >> DRC_SERVO_LEVEL_SHIFT) +
	       DRC_SERVO_LEVEL_DB;
}

static void servo_init(struct drc_servo *v, const struct drc_curve *c)
{
	v->envelope = DRC_NOISE_MAX;
	v->mean = DRC_NOISE_MAX;
	v->noise = DRC_NOISE_MAX;
	v->noise_step = DRC_NOISE_MAX >> DRC_NOISE_RISE_SHIFT;
	v->speech = c->target;
	v->speech_held = c->target;
	v->gain = DRC_SERVO_ONE;
	v->pause_gain = DRC_SERVO_ONE;
}

static s16 drc_sample(struct drc *drc, s16 x)
{
	u32 mag = (u32)(x < 0 ? -(s32)x : x) << DRC_LEVEL_SHIFT;
	bool servo = drc->curve->servo_max > DRC_SERVO_ONE;
	s32 target, delayed;
	s64 diff, y;

	if (mag > drc->level)
		drc->level += (mag - drc->level) >> DRC_ATTACK_SHIFT;
	else
		drc->level -= ((u64)(drc->level - mag) * DRC_RELEASE_Q16) >>
			      DRC_LEVEL_SHIFT;

	target = curve_gain(drc, servo ? servo_level_db(drc, mag) :
					 level_db(drc->level)) *
		 (1 << (DRC_GAMMA_SHIFT - DRC_DB_SHIFT));
	diff = (s64)target - drc->gamma;
	drc->gamma += (diff * (diff > 0 ? drc_release[drc->zone] :
					  drc_attack[drc->zone])) >> DRC_GAMMA_SHIFT;

	delayed = drc->delay[drc->pos];
	drc->delay[drc->pos] = x;
	drc->pos = (drc->pos + 1) % DRC_DELAY;

	y = ((s64)delayed * gamma_gain(drc->gamma)) >> DRC_Q15_SHIFT;
	y = (y * drc->makeup) >> DRC_GAIN_SHIFT;
	if (servo)
		y = (y * drc->servo.gain) >> DRC_SERVO_SHIFT;

	return dsp_clamp(y, INT16_MIN + 1, INT16_MAX);
}

/**
 * drc_run() - run the dynamics stage on a block of samples in place
 * @drc: compressor state
 * @samples: @count samples at 16000 Hz
 * @count: number of samples
 *
 * Level control gain, detector, static curve, gain smoothing, look-ahead
 * delay and make-up gain of the compressor of the specification. An
 * instance of the type DRC_NONE leaves the samples as they are.
 */
void drc_run(struct drc *drc, s16 *samples, unsigned int count)
{
	unsigned int n;

	if (!drc->curve)
		return;

	for (n = 0; n < count; n++)
		samples[n] = drc_sample(drc, samples[n]);
}

/**
 * drc_makeup_set() - set the make-up gain for the band of the call
 * @drc: compressor state
 * @type: the instance of the processing chain
 * @wideband: true for a wideband call
 */
void drc_makeup_set(struct drc *drc, enum drc_type type, bool wideband)
{
	drc->makeup = wideband ? drc_curves[type].makeup_wide :
				 drc_curves[type].makeup_narrow;
}

/**
 * drc_init() - put a compressor into its start state
 * @drc: compressor state
 * @type: the instance of the processing chain; DRC_NONE for no processing
 * @wideband: true for a wideband call
 */
void drc_init(struct drc *drc, enum drc_type type, bool wideband)
{
	memset(drc, 0, sizeof(*drc));
	if (type == DRC_NONE)
		return;

	drc->curve = &drc_curves[type];
	drc->level = DRC_NOISE_MIN;
	servo_init(&drc->servo, drc->curve);
	drc_makeup_set(drc, type, wideband);
}
