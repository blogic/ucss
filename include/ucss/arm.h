/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_ARM_H
#define UCSS_ARM_H

#define ARM_MODE_USR		0x10
#define ARM_MODE_FIQ		0x11
#define ARM_MODE_IRQ		0x12
#define ARM_MODE_SVC		0x13
#define ARM_MODE_ABT		0x17
#define ARM_MODE_UND		0x1b
#define ARM_MODE_SYS		0x1f
#define ARM_MODE_MASK		0x1f

#define ARM_PSR_F		0x40
#define ARM_PSR_I		0x80

#define CP15_CTRL_M		(1 << 0)
#define CP15_CTRL_A		(1 << 1)
#define CP15_CTRL_C		(1 << 2)
#define CP15_CTRL_I		(1 << 12)
#define CP15_CTRL_V		(1 << 13)
#define CP15_CTRL_RESET		0x00050078

#define CRASH_UNDEF		1
#define CRASH_SWI		2
#define CRASH_PABT		3
#define CRASH_DABT		4

#endif
