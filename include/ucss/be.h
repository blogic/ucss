/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_BE_H
#define UCSS_BE_H

#include <ucss/types.h>

static inline u16 be16_get(const u8 *p)
{
	return p[0] << 8 | p[1];
}

static inline u32 be32_get(const u8 *p)
{
	return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static inline void be16_put(u8 *p, u16 v)
{
	p[0] = v >> 8;
	p[1] = v;
}

static inline void be32_put(u8 *p, u32 v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

#endif
