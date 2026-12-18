/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_IO_H
#define UCSS_IO_H

#include <ucss/types.h>

static inline u32 readl(uintptr_t addr)
{
	return *(volatile u32 *)addr;
}

static inline void writel(u32 val, uintptr_t addr)
{
	*(volatile u32 *)addr = val;
}

static inline u16 readw(uintptr_t addr)
{
	return *(volatile u16 *)addr;
}

static inline void writew(u16 val, uintptr_t addr)
{
	*(volatile u16 *)addr = val;
}

#endif
