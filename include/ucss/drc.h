/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_DRC_H
#define UCSS_DRC_H

#include <ucss/types.h>

#define DRC_DELAY		80

enum drc_type {
	DRC_NONE,
	DRC_EAR,
	DRC_EAR_SPEAKER,
	DRC_LOUDSPEAKER,
	DRC_LOUDSPEAKER_HANDSET,
	DRC_LOUDSPEAKER_HEADSET,
	DRC_SEND_HANDSFREE,
	DRC_TYPE_NUM,
};

struct drc_servo {
	u32 envelope;
	u32 mean;
	u32 noise;
	u32 noise_step;
	u32 speech;
	u32 speech_held;
	s32 gain;
	s32 pause_gain;
	s32 run;
};

struct drc {
	const struct drc_curve *curve;
	struct drc_servo servo;
	u32 level;
	s32 gamma;
	u32 makeup;
	unsigned int zone;
	unsigned int pos;
	s16 delay[DRC_DELAY];
};

void drc_init(struct drc *drc, enum drc_type type, bool wideband);
void drc_makeup_set(struct drc *drc, enum drc_type type, bool wideband);
void drc_run(struct drc *drc, s16 *samples, unsigned int count);

#endif
