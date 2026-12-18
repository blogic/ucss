// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/board.h>
#include <ucss/mmu.h>
#include <ucss/rsc.h>

volatile struct boot_config boot_config __section(".boot_config");

static const struct mmu_region board_map[] = {
	{ 0x00000000, 0x00200000, MMU_ATTR_UNCACHED },
	{ 0x00a00000, 0x00100000, MMU_ATTR_UNCACHED },
	{ 0x05000000, 0x01400000, MMU_ATTR_UNCACHED },
	{ 0x08200000, 0x00100000, MMU_ATTR_UNCACHED },
	{ 0x08300000, 0x00f00000, MMU_ATTR_UNCACHED },
};

/**
 * board_mmu_init() - map the CSS address space and enable the MMU
 *
 * The memory that the host shares comes from the resource table.
 */
void board_mmu_init(void)
{
	volatile struct rsc_host *host = rsc_host_get();
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(board_map); i++)
		mmu_map(board_map[i].addr, board_map[i].size,
			board_map[i].attr);

	if (rsc_valid() && host->dma_size)
		mmu_map(host->dma_addr, host->dma_size, MMU_ATTR_UNCACHED);

	mmu_enable();
}
