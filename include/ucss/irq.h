/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_IRQ_H
#define UCSS_IRQ_H

#include <ucss/types.h>

#define IRQ_NUM			64

#define IRQ_LINE_SEC		1
#define IRQ_LINE_SW2		31
#define IRQ_LINE_TIMER1		35
#define IRQ_LINE_TIMER0		41
#define IRQ_LINE_BMP_FSI	54

enum irq_mode {
	IRQ_MODE_IRQ,
	IRQ_MODE_FIQ,
};

enum irq_trigger {
	IRQ_TRIGGER_LEVEL,
	IRQ_TRIGGER_EDGE,
};

typedef void (*irq_handler_t)(unsigned int line, void *arg);

struct irq_line {
	enum irq_mode mode;
	unsigned int prio;
	enum irq_trigger trigger;
	irq_handler_t handler;
	void *arg;
};

void irq_init(void);
int irq_setup(unsigned int line, const struct irq_line *cfg);
void irq_enable(unsigned int line);
void irq_disable(unsigned int line);
void irq_sw2_raise(void);
u32 irq_count(unsigned int line);
u32 irq_spurious_count(void);
void irq_handle(void);
void fiq_handle(void);

#endif
