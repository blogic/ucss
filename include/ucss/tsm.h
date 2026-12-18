/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_TSM_H
#define UCSS_TSM_H

#include <ucss/types.h>

#define TSM_RATE_FACTOR		2
#define TSM_BLOCK		(80 * TSM_RATE_FACTOR)
#define TSM_HISTORY		(120 * TSM_RATE_FACTOR)
#define TSM_LOOK_MIN		(120 * TSM_RATE_FACTOR)
#define TSM_LOOK_MAX		(200 * TSM_RATE_FACTOR)
#define TSM_FADE		20
#define TSM_OUT_SIZE		(TSM_BLOCK + TSM_HISTORY)

enum tsm_step {
	TSM_STEP_DECIDE,
	TSM_STEP_REMOVE_FADE,
	TSM_STEP_INSERT_COPY,
};

struct tsm_stats {
	u32 removed;
	u32 inserted;
	u32 operations;
};

struct tsm {
	s16 x[TSM_HISTORY + TSM_LOOK_MAX];
	s16 out[TSM_OUT_SIZE];
	s16 fade_out[TSM_FADE];
	unsigned int look;
	unsigned int out_len;
	unsigned int hop;
	unsigned int tries;
	unsigned int slope;
	enum tsm_step step;
	s32 gap;
	s32 tokens;
	bool open;
	bool insert;
	struct tsm_stats stats;
};

void tsm_init(struct tsm *t);
void tsm_request(struct tsm *t, bool insert, u32 gap);
void tsm_feed(struct tsm *t, const s16 *frame);
bool tsm_block(struct tsm *t, s16 *out);

#endif
