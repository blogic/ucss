// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/cpu.h>
#include <ucss/io.h>
#include <ucss/irq.h>

#define PLICU_BASE		0x08a00000
#define PLICU_CLR_INT(l)	(PLICU_BASE + 0x00 + ((l) / 32) * 4)
#define PLICU_EDGE_LVL(l)	(PLICU_BASE + 0x08 + ((l) / 32) * 4)
#define PLICU_SW_CH_REQ		(PLICU_BASE + 0x18)
#define PLICU_CAUSE		(PLICU_BASE + 0x2c)
#define PLICU_SET_MASK(l)	(PLICU_BASE + 0x3c + ((l) / 32) * 4)
#define PLICU_CLR_MASK(l)	(PLICU_BASE + 0x44 + ((l) / 32) * 4)
#define PLICU_PRIO(l)		(PLICU_BASE + 0x4c + ((l) / 8) * 4)
#define PLICU_FIQ_SEL(l)	(PLICU_BASE + 0x6c + ((l) / 32) * 4)
#define PLICU_FIQ_CAUSE		(PLICU_BASE + 0x7c)
#define PLICU_PRI_MASK		(PLICU_BASE + 0x84)
#define PLICU_PRI_MASK_FIQ	(PLICU_BASE + 0x88)

#define PLICU_PRIO_MAX		15
#define PLICU_SW2_REQ		BIT(1)

struct irq_action {
	irq_handler_t handler;
	void *arg;
	u8 prio;
	u32 count;
};

static struct irq_action irq_table[IRQ_NUM];
static u32 irq_spurious;

static void plicu_bit_update(uintptr_t reg, unsigned int line, bool set)
{
	u32 val = readl(reg);

	if (set)
		val |= BIT(line % 32);
	else
		val &= ~BIT(line % 32);

	writel(val, reg);
}

static void plicu_prio_set(unsigned int line, unsigned int prio)
{
	unsigned int shift = (line % 8) * 4;
	u32 val = readl(PLICU_PRIO(line));

	val &= ~(0xfu << shift);
	val |= prio << shift;
	writel(val, PLICU_PRIO(line));
}

/**
 * irq_init() - put the PLICU in a defined state with all lines masked
 *
 * Must run with IRQ and FIQ masked in the CPSR.
 */
void irq_init(void)
{
	unsigned int i;

	writel(0xffffffff, PLICU_BASE + 0x00);
	writel(0xffffffff, PLICU_BASE + 0x04);
	writel(0, PLICU_BASE + 0x08);
	writel(0, PLICU_BASE + 0x0c);
	writel(0xffffffff, PLICU_BASE + 0x44);
	writel(0xffffffff, PLICU_BASE + 0x48);

	for (i = 0; i < IRQ_NUM / 8; i++)
		writel(0, PLICU_BASE + 0x4c + i * 4);

	writel(0, PLICU_PRI_MASK);
	writel(0, PLICU_PRI_MASK_FIQ);
	writel(0, PLICU_BASE + 0x6c);
	writel(0, PLICU_BASE + 0x70);
}

/**
 * irq_setup() - configure a PLICU line and attach its handler
 * @line: PLICU line, 0 to 63
 * @cfg: mode, priority, trigger and handler of the line
 *
 * The line stays masked; irq_enable() unmasks it.
 *
 * Return: 0 on success, -1 on a bad line, a bad priority or a line in use.
 */
int irq_setup(unsigned int line, const struct irq_line *cfg)
{
	u32 flags;

	if (line >= IRQ_NUM || cfg->prio > PLICU_PRIO_MAX ||
	    !cfg->handler || irq_table[line].handler)
		return -1;

	flags = cpu_irq_save();
	writel(BIT(line % 32), PLICU_CLR_MASK(line));
	irq_table[line].handler = cfg->handler;
	irq_table[line].arg = cfg->arg;
	irq_table[line].prio = cfg->prio;
	irq_table[line].count = 0;
	plicu_bit_update(PLICU_FIQ_SEL(line), line, cfg->mode == IRQ_MODE_FIQ);
	plicu_prio_set(line, cfg->prio);
	plicu_bit_update(PLICU_EDGE_LVL(line), line,
			 cfg->trigger == IRQ_TRIGGER_EDGE);
	writel(BIT(line % 32), PLICU_CLR_INT(line));
	cpu_irq_restore(flags);

	return 0;
}

/**
 * irq_enable() - unmask a PLICU line
 * @line: PLICU line, 0 to 63
 */
void irq_enable(unsigned int line)
{
	if (line < IRQ_NUM)
		writel(BIT(line % 32), PLICU_SET_MASK(line));
}

/**
 * irq_disable() - mask a PLICU line
 * @line: PLICU line, 0 to 63
 */
void irq_disable(unsigned int line)
{
	if (line < IRQ_NUM)
		writel(BIT(line % 32), PLICU_CLR_MASK(line));
}

/**
 * irq_sw2_raise() - raise software line 31 as a level-triggered request
 *
 * The dispatch masks the line again before it calls the handler.
 */
void irq_sw2_raise(void)
{
	irq_enable(IRQ_LINE_SW2);
	writel(PLICU_SW2_REQ, PLICU_SW_CH_REQ);
}

/**
 * irq_count() - number of times the handler of a line ran
 * @line: PLICU line, 0 to 63
 *
 * Return: the count, or 0 for a bad line.
 */
u32 irq_count(unsigned int line)
{
	return line < IRQ_NUM ? irq_table[line].count : 0;
}

/**
 * irq_spurious_count() - number of interrupts with no line or no handler
 *
 * Return: the count.
 */
u32 irq_spurious_count(void)
{
	return irq_spurious;
}

static int plicu_select(uintptr_t cause)
{
	int line, best = -1, best_prio = -1;
	unsigned int word;
	u32 bits;

	for (word = 0; word < 2; word++) {
		bits = readl(cause + word * 4);
		while (bits) {
			line = word * 32 + __builtin_ctz(bits);
			bits &= bits - 1;
			if (irq_table[line].prio > best_prio) {
				best = line;
				best_prio = irq_table[line].prio;
			}
		}
	}

	return best;
}

static void plicu_dispatch(uintptr_t cause)
{
	struct irq_action *action;
	int line = plicu_select(cause);

	if (line < 0) {
		irq_spurious++;
		return;
	}

	writel(BIT(line % 32), PLICU_CLR_INT(line));
	if (line == IRQ_LINE_SW2)
		irq_disable(line);

	action = &irq_table[line];
	if (!action->handler) {
		irq_disable(line);
		irq_spurious++;
		return;
	}

	action->count++;
	action->handler(line, action->arg);
}

/**
 * irq_handle() - serve the most urgent pending IRQ line; IRQ vector entry
 */
void irq_handle(void)
{
	plicu_dispatch(PLICU_CAUSE);
}

/**
 * fiq_handle() - serve the most urgent pending FIQ line; FIQ vector entry
 */
void fiq_handle(void)
{
	plicu_dispatch(PLICU_FIQ_CAUSE);
}
