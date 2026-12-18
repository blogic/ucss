/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_TDM_H
#define UCSS_TDM_H

#include <ucss/types.h>

struct tdm_stats {
	u32 rx_empty;
	u32 rx_extra;
	u32 tx_extra;
};

void tdm_open(void);
s16 tdm_exchange(s16 out);
void tdm_stats_get(struct tdm_stats *stats);

#endif
