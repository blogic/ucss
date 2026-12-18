/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_AEC_POST_H
#define UCSS_AEC_POST_H

#include <ucss/types.h>

#define AEC_POST_BLOCK		160

enum aec_post_mode {
	AEC_POST_HANDSET,
	AEC_POST_HEADSET,
	AEC_POST_HANDSFREE,
	AEC_POST_LOUDSPEAKER,
	AEC_POST_MODE_NUM,
};

struct aec_post_flags {
	bool fe0;
	bool fe;
	bool ne;
	bool onset;
	bool pc;
};

void aec_post_reset(enum aec_post_mode mode);
void aec_post_analyse(const s16 *z, const s16 *r,
		      const struct aec_post_flags *flags);
void aec_post_gain(void);
void aec_post_synth(s16 *out);

#endif
