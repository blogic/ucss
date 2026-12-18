/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_TONE_H
#define UCSS_TONE_H

#include <ucss/types.h>

#define TONE_RATE		16000
#define TONE_GENERATORS		2
#define TONE_SEGMENTS		8

struct tone_segment {
	u16 freq[TONE_GENERATORS];
	u16 ms;
};

struct tone_program {
	struct tone_segment seg[TONE_SEGMENTS];
	unsigned int count;
	unsigned int loop_from;
	bool loop;
	u16 level;
	u32 limit_ms;
};

struct tone {
	struct tone_program prog;
	u32 phase[TONE_GENERATORS];
	u32 step[TONE_GENERATORS];
	unsigned int seg;
	u32 seg_pos;
	u32 elapsed;
	s32 gain;
	bool sound;
	bool active;
	bool stopping;
};

void tone_start(struct tone *t, const struct tone_program *prog);
void tone_stop(struct tone *t);
bool tone_active(const struct tone *t);
void tone_mix(struct tone *t, s32 *mix, unsigned int count);

#endif
