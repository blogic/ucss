/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

OUTPUT_ARCH(arm)
ENTRY(_start)

MEMORY
{
	itcm (rwx)	: ORIGIN = 0x00000000, LENGTH = 0x44000
	dtcm (rw)	: ORIGIN = 0x00100000, LENGTH = 0x20000
	ahbram (rw)	: ORIGIN = 0x08200000, LENGTH = 0x10000
}

SECTIONS
{
	.text : {
		KEEP(*(.vectors))
		. = 0x380;
		KEEP(*(.boot_config))
		. = 0x400;
		*(.text .text.*)
		*(.rodata .rodata.*)
	} > itcm

	.data : ALIGN(4) {
		__data_start = .;
		*(.data .data.*)
		. = ALIGN(4);
		__data_end = .;
	} > dtcm AT > itcm
	__data_load = LOADADDR(.data);

	.bss (NOLOAD) : ALIGN(4) {
		__bss_start = .;
		*(.bss .bss.* COMMON)
		. = ALIGN(4);
		__bss_end = .;
	} > dtcm

	.stack (NOLOAD) : ALIGN(8) {
		*(.stack)
	} > dtcm

	.ahbram (NOLOAD) : {
		KEEP(*(.log))
		KEEP(*(.crash))
		. = ALIGN(0x4000);
		KEEP(*(.mmu_table))
	} > ahbram

	.resource_table : ALIGN(8) {
		KEEP(*(.resource_table))
	} > ahbram

	/DISCARD/ : {
		*(.ARM.exidx*)
		*(.ARM.extab*)
		*(.comment)
		*(.note*)
	}
}

ASSERT(boot_config == 0x380, "boot_config must sit at ITCM offset 0x380")
ASSERT(log_ring == 0x08200000, "log_ring must sit at the start of AHB RAM")
