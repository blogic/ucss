/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_CPU_H
#define UCSS_CPU_H

#include <ucss/arm.h>
#include <ucss/types.h>

#ifdef __arm__
#define CP15_READ(name, crn, crm, op2)					\
static inline u32 cp15_##name##_read(void)				\
{									\
	u32 val;							\
									\
	asm volatile("mrc p15, 0, %0, " #crn ", " #crm ", " #op2	\
		     : "=r" (val));					\
	return val;							\
}

#define CP15_WRITE(name, crn, crm, op2)					\
static inline void cp15_##name##_write(u32 val)				\
{									\
	asm volatile("mcr p15, 0, %0, " #crn ", " #crm ", " #op2	\
		     : : "r" (val) : "memory");				\
}

CP15_READ(id, c0, c0, 0)
CP15_READ(cache_type, c0, c0, 1)
CP15_READ(tcm_status, c0, c0, 2)
CP15_READ(control, c1, c0, 0)
CP15_WRITE(control, c1, c0, 0)
CP15_WRITE(ttb, c2, c0, 0)
CP15_WRITE(dacr, c3, c0, 0)
CP15_READ(dfsr, c5, c0, 0)
CP15_READ(ifsr, c5, c0, 1)
CP15_READ(far, c6, c0, 0)
CP15_WRITE(wfi, c7, c0, 4)
CP15_WRITE(cache_invalidate, c7, c7, 0)
CP15_WRITE(wb_drain, c7, c10, 4)
CP15_WRITE(tlb_invalidate, c8, c7, 0)
CP15_READ(dtcm_region, c9, c1, 0)
CP15_READ(itcm_region, c9, c1, 1)

static inline u32 cpu_irq_save(void)
{
	u32 flags, tmp;

	asm volatile("mrs %0, cpsr\n\t"
		     "orr %1, %0, %2\n\t"
		     "msr cpsr_c, %1"
		     : "=r" (flags), "=r" (tmp)
		     : "I" (ARM_PSR_I | ARM_PSR_F)
		     : "memory");

	return flags;
}

static inline void cpu_irq_restore(u32 flags)
{
	asm volatile("msr cpsr_c, %0" : : "r" (flags) : "memory");
}

static inline void cpu_irq_enable(void)
{
	u32 tmp;

	asm volatile("mrs %0, cpsr\n\t"
		     "bic %0, %0, %1\n\t"
		     "msr cpsr_c, %0"
		     : "=r" (tmp)
		     : "I" (ARM_PSR_I | ARM_PSR_F)
		     : "memory");
}

static inline void cpu_wfi(void)
{
	cp15_wfi_write(0);
}

void cpu_banked_get(u32 mode, u32 *regs);
#else
static inline u32 cpu_irq_save(void)
{
	return 0;
}

static inline void cpu_irq_restore(u32 flags)
{
	(void)flags;
}
#endif

#endif
