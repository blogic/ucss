/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_DCLASS_H
#define UCSS_DCLASS_H

#include <ucss/types.h>

#define DCLASS_RATE_FALLBACK	19010416
#define DCLASS_RATE_FIRST	27648000

int dclass_open(u32 rate_hz);
void dclass_feed(const s16 *samples);
u32 dclass_fill_count(void);

#endif
