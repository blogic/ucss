/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_PLC_H
#define UCSS_PLC_H

#include <ucss/types.h>

#define PLC_HISTORY_MAX		640
#define PLC_PERIOD_MAX		320

enum plc_gain_state {
	PLC_GAIN_PASS,
	PLC_GAIN_HOLD,
	PLC_GAIN_FALL,
	PLC_GAIN_FLOOR,
	PLC_GAIN_RECOVERY,
};

struct plc_set;

struct plc {
	const struct plc_set *set;
	s16 hist[PLC_HISTORY_MAX];
	s16 pitch[PLC_PERIOD_MAX];
	unsigned int period;
	unsigned int phase;
	unsigned int crossings;
	unsigned int hold_rest;
	s32 gain;
	enum plc_gain_state gain_state;
	bool loss;
};

void plc_init(struct plc *p, bool wideband);
void plc_good(struct plc *p, const s16 *x, s16 *y);
void plc_lost(struct plc *p, s16 *y);

#endif
