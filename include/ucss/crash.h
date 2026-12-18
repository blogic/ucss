/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_CRASH_H
#define UCSS_CRASH_H

#include <ucss/types.h>

#define CRASH_MAGIC		0x48535243

struct crash_frame {
	u32 r[13];
	u32 lr;
};

struct crash_dump {
	u32 magic;
	u32 kind;
	u32 r[16];
	u32 cpsr;
	u32 fsr;
	u32 far;
};

void crash_handle(u32 kind, struct crash_frame *frame, u32 spsr) __noreturn;

#endif
