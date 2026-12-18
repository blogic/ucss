// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/cpu.h>
#include <ucss/mmu.h>

#define MMU_ENTRIES		4096
#define MMU_SECTION_SHIFT	20
#define MMU_DESC_SECTION	0x12
#define MMU_DESC_AP_RW		(3 << 10)
#define MMU_DACR_CLIENT0	0x1

static u32 mmu_table[MMU_ENTRIES] __section(".mmu_table") __aligned(16384);

/**
 * mmu_map() - map a range 1:1 with section descriptors
 * @addr: start address, rounded down to a 1 MiB section
 * @size: length in bytes, rounded up to whole sections
 * @attr: memory type of the range
 *
 * A later call overrides the sections that an earlier call mapped.
 */
void mmu_map(u32 addr, u32 size, enum mmu_attr attr)
{
	u32 first = addr >> MMU_SECTION_SHIFT;
	u32 last = (addr + size - 1) >> MMU_SECTION_SHIFT;
	u32 i;

	for (i = first; i <= last && i < MMU_ENTRIES; i++)
		mmu_table[i] = (i << MMU_SECTION_SHIFT) | MMU_DESC_AP_RW |
			       MMU_DESC_SECTION | attr;
}

/**
 * mmu_enable() - load the section table and turn on the MMU and caches
 */
void mmu_enable(void)
{
	u32 ctrl;

	cp15_wb_drain_write(0);
	cp15_cache_invalidate_write(0);
	cp15_tlb_invalidate_write(0);
	cp15_ttb_write((uintptr_t)mmu_table);
	cp15_dacr_write(MMU_DACR_CLIENT0);

	ctrl = cp15_control_read();
	ctrl |= CP15_CTRL_M | CP15_CTRL_C | CP15_CTRL_I;
	cp15_control_write(ctrl);

	asm volatile("nop\n\tnop\n\tnop" ::: "memory");
}
