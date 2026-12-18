/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_BOARD_H
#define UCSS_BOARD_H

#define BOARD_DTCM_REGION	0x00100021

#ifndef __ASSEMBLY__

#include <ucss/types.h>

#define UART1_BASE		0x05a00000
#define UART_TX_DATA		0x2c
#define UART_STAT		0x34
#define UART_STAT_TX_FULL	BIT(1)

struct boot_config {
	u32 dram_addr;
	u32 dram_size;
	s32 uart;
	u32 cfifo_l2c;
	u32 cfifo_c2l;
};

extern volatile struct boot_config boot_config;

void board_mmu_init(void);

#endif

#endif
