// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/cpu.h>
#include <ucss/io.h>
#include <ucss/irq.h>
#include <ucss/sec.h>

#define SEC_BASE		0x00a00000
#define SEC_HOST_MSG(n)		(SEC_BASE + 0x000 + (n) * 4)
#define SEC_CSS_MSG(n)		(SEC_BASE + 0x100 + (n) * 4)
#define SEC_HOST_PENDING(n)	(SEC_BASE + 0x600 + ((n) / 32) * 4)
#define SEC_HOST_MASK(n)	(SEC_BASE + 0x608 + ((n) / 32) * 4)
#define SEC_HOST_OVR(n)		(SEC_BASE + 0x610 + ((n) / 32) * 4)
#define SEC_HOST_CAUSE		(SEC_BASE + 0x618)

#define SEC_IRQ_PRIO		7

struct sec_action {
	sec_handler_t handler;
	void *arg;
};

static struct sec_action sec_table[SEC_MSG_NUM];

static void sec_bit_set(uintptr_t reg, unsigned int msg)
{
	writel(readl(reg) | BIT(msg % 32), reg);
}

static void sec_msg_serve(unsigned int msg)
{
	u32 val;

	writel(BIT(msg % 32), SEC_HOST_PENDING(msg));
	val = readl(SEC_HOST_MSG(msg));

	if (sec_table[msg].handler)
		sec_table[msg].handler(msg, val, sec_table[msg].arg);
}

static void sec_irq(unsigned int line, void *arg)
{
	unsigned int word, msg;
	u32 cause[2];

	(void)line;
	(void)arg;

	cause[0] = readl(SEC_HOST_CAUSE);
	cause[1] = readl(SEC_HOST_CAUSE + 4);

	for (word = 0; word < 2; word++) {
		while (cause[word]) {
			msg = word * 32 + __builtin_ctz(cause[word]);
			cause[word] &= cause[word] - 1;
			sec_msg_serve(msg);
		}
	}
}

/**
 * sec_init() - reset the CSS side of the SEC and enable its PLICU line
 *
 * Clears the mask and overwrite words, which keep their values over a stop
 * of the core.
 */
void sec_init(void)
{
	static const struct irq_line line = {
		.mode = IRQ_MODE_IRQ,
		.prio = SEC_IRQ_PRIO,
		.trigger = IRQ_TRIGGER_LEVEL,
		.handler = sec_irq,
	};

	writel(0, SEC_BASE + 0x608);
	writel(0, SEC_BASE + 0x60c);
	writel(0, SEC_BASE + 0x610);
	writel(0, SEC_BASE + 0x614);

	irq_setup(IRQ_LINE_SEC, &line);
	irq_enable(IRQ_LINE_SEC);
}

/**
 * sec_rx_register() - serve a host message by interrupt
 * @msg: host message number, 0 to 63
 * @handler: called in IRQ mode with the message value
 * @arg: argument for @handler
 *
 * Sets the overwrite bit, so that the host can write the word again while
 * a request is still pending, clears a stale request and unmasks it.
 *
 * Return: 0 on success, -1 on a bad message number or a message in use.
 */
int sec_rx_register(unsigned int msg, sec_handler_t handler, void *arg)
{
	u32 flags;

	if (msg >= SEC_MSG_NUM || !handler || sec_table[msg].handler)
		return -1;

	flags = cpu_irq_save();
	sec_table[msg].handler = handler;
	sec_table[msg].arg = arg;
	sec_bit_set(SEC_HOST_OVR(msg), msg);
	writel(BIT(msg % 32), SEC_HOST_PENDING(msg));
	sec_bit_set(SEC_HOST_MASK(msg), msg);
	cpu_irq_restore(flags);

	return 0;
}

/**
 * sec_send() - write a CSS message word for the host
 * @msg: CSS message number, 0 to 63
 * @val: value of the word
 *
 * The receiver must not need every value: a write while the host has not
 * cleared the previous one can replace it.
 */
void sec_send(unsigned int msg, u32 val)
{
	if (msg < SEC_MSG_NUM)
		writel(val, SEC_CSS_MSG(msg));
}
