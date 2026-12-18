/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_TIME_H
#define UCSS_TIME_H

#include <ucss/types.h>

#define TICK_US			1000

u32 rtc_read(void);
u32 time_us(void);
void udelay(u32 us);

int tick_init(u32 rate_hz);
u32 tick_count(void);

#endif
