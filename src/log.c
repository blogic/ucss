// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/board.h>
#include <ucss/cpu.h>
#include <ucss/io.h>
#include <ucss/log.h>

#define LOG_MAGIC		0x474f4c55
#define LOG_RING_SIZE		0x4000
#define LOG_LINE_MAX		160

struct log_ring {
	u32 magic;
	u32 size;
	u32 head;
	u32 reserved;
	char data[LOG_RING_SIZE - 16];
};

struct log_ring log_ring __section(".log") __aligned(4);

static u32 log_pos;
static bool log_uart;

/**
 * uart_putc() - write one character to the console UART by polling
 * @c: character to write
 *
 * The host owns and configures the UART; this only waits for TX space.
 */
void uart_putc(char c)
{
	while (readw(UART1_BASE + UART_STAT) & UART_STAT_TX_FULL)
		;

	writew((u8)c, UART1_BASE + UART_TX_DATA);
}

/**
 * log_init() - reset the log ring
 * @uart: also copy every log line to the console UART
 */
void log_init(bool uart)
{
	log_ring.size = sizeof(log_ring.data);
	log_ring.head = 0;
	log_ring.reserved = 0;
	log_pos = 0;
	log_uart = uart;
	log_ring.magic = LOG_MAGIC;
}

static void log_putc(char c)
{
	log_ring.data[log_pos] = c;
	if (++log_pos == sizeof(log_ring.data))
		log_pos = 0;
	log_ring.data[log_pos] = '\0';
	log_ring.head++;

	if (!log_uart)
		return;

	if (c == '\n')
		uart_putc('\r');
	uart_putc(c);
}

/**
 * log_write() - append raw characters to the log ring
 * @buf: characters to append
 * @len: number of characters
 */
void log_write(const char *buf, size_t len)
{
	u32 flags = cpu_irq_save();

	while (len--)
		log_putc(*buf++);

	cpu_irq_restore(flags);
}

/**
 * log_printf() - append a formatted message to the log ring
 * @fmt: format string, see vsnprintf()
 *
 * The message is cut at LOG_LINE_MAX - 1 characters.
 *
 * Return: the number of characters appended.
 */
int log_printf(const char *fmt, ...)
{
	char line[LOG_LINE_MAX];
	va_list ap;
	int len;

	va_start(ap, fmt);
	len = vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);

	if (len >= (int)sizeof(line))
		len = sizeof(line) - 1;

	log_write(line, len);

	return len;
}
