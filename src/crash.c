// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/cpu.h>
#include <ucss/crash.h>
#include <ucss/log.h>
#include <ucss/sec.h>
#include <ucss/string.h>

struct crash_dump crash_dump __section(".crash") __aligned(4);

static const char * const crash_names[] = {
	[CRASH_UNDEF] = "undefined instruction",
	[CRASH_SWI] = "software interrupt",
	[CRASH_PABT] = "prefetch abort",
	[CRASH_DABT] = "data abort",
};

static u32 crash_pc_offset(u32 kind)
{
	return kind == CRASH_DABT ? 8 : 4;
}

static void crash_fault_get(u32 kind, struct crash_dump *dump)
{
	dump->fsr = 0;
	dump->far = 0;

	if (kind == CRASH_DABT) {
		dump->fsr = cp15_dfsr_read();
		dump->far = cp15_far_read();
	} else if (kind == CRASH_PABT) {
		dump->fsr = cp15_ifsr_read();
	}
}

static void crash_log(const struct crash_dump *dump)
{
	unsigned int i;

	log_printf("crash: %s at pc %08x cpsr %08x fsr %08x far %08x\n",
		   dump->kind < ARRAY_SIZE(crash_names) ?
		   crash_names[dump->kind] : "unknown",
		   dump->r[15], dump->cpsr, dump->fsr, dump->far);

	for (i = 0; i < 16; i += 4)
		log_printf("crash: r%-2u %08x %08x %08x %08x\n", i,
			   dump->r[i], dump->r[i + 1], dump->r[i + 2],
			   dump->r[i + 3]);
}

/**
 * crash_handle() - record a fatal exception and stop the core
 * @kind: one of the CRASH_* exception kinds
 * @frame: r0 to r12 and the exception link register, as saved on entry
 * @spsr: the saved program status of the interrupted mode
 *
 * Writes the registers to the crash block in AHB RAM, logs them, reports
 * the crash to the host through the SEC panic message and then waits for
 * ever.
 */
void crash_handle(u32 kind, struct crash_frame *frame, u32 spsr)
{
	struct crash_dump *dump = &crash_dump;
	u32 banked[2];

	memcpy(dump->r, frame->r, sizeof(frame->r));
	cpu_banked_get(spsr & ARM_MODE_MASK, banked);
	dump->r[13] = banked[0];
	dump->r[14] = banked[1];
	dump->r[15] = frame->lr - crash_pc_offset(kind);
	dump->cpsr = spsr;
	dump->kind = kind;
	crash_fault_get(kind, dump);
	dump->magic = CRASH_MAGIC;

	crash_log(dump);
	sec_send(SEC_MSG_PANIC, kind);

	for (;;)
		cpu_wfi();
}
