/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_MMU_H
#define UCSS_MMU_H

#include <ucss/types.h>

#define MMU_SECTION_SIZE	0x00100000

enum mmu_attr {
	MMU_ATTR_UNCACHED = 0,
	MMU_ATTR_CACHED = BIT(3) | BIT(2),
};

struct mmu_region {
	u32 addr;
	u32 size;
	enum mmu_attr attr;
};

void mmu_map(u32 addr, u32 size, enum mmu_attr attr);
void mmu_enable(void);

#endif
