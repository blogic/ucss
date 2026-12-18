// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/event.h>
#include <ucss/io.h>
#include <ucss/irq.h>
#include <ucss/time.h>

#define RTC_TIME		0x05600014

#define TIMER0_BASE		0x08900000
#define TIMER_LOAD		0x00
#define TIMER_CONTROL		0x08
#define TIMER_INTCLR		0x0c
#define TIMER_BGLOAD		0x18

#define TIMER_CTRL_32BIT	BIT(1)
#define TIMER_CTRL_INT		BIT(5)
#define TIMER_CTRL_PERIODIC	BIT(6)
#define TIMER_CTRL_ENABLE	BIT(7)
#define TIMER_CTRL_TICK		(TIMER_CTRL_PERIODIC | TIMER_CTRL_INT | \
				 TIMER_CTRL_32BIT)

#define TIMER0_PRIO		8

static volatile u32 tick_counter;

/**
 * rtc_read() - read the free-running RTC counter
 *
 * Reads until two reads agree. The counter counts microseconds on the D735.
 *
 * Return: the counter value.
 */
u32 rtc_read(void)
{
	u32 a, b;

	do {
		a = readl(RTC_TIME);
		b = readl(RTC_TIME);
	} while (a != b);

	return a;
}

/**
 * time_us() - time in microseconds from the RTC counter
 *
 * Wraps after 2^32 microseconds; compare values with a subtraction.
 *
 * Return: the time.
 */
u32 time_us(void)
{
	return rtc_read();
}

/**
 * udelay() - busy wait
 * @us: time to wait in microseconds
 */
void udelay(u32 us)
{
	u32 start = time_us();

	while (time_us() - start < us)
		;
}

static void tick_irq(unsigned int line, void *arg)
{
	(void)line;
	(void)arg;

	writel(0, TIMER0_BASE + TIMER_INTCLR);
	tick_counter++;
	event_post(EVENT_TICK);
}

/**
 * tick_init() - start timer instance 0 as a periodic tick of TICK_US
 * @rate_hz: rate of the CSS bus clock that drives the timer
 *
 * The host must have released reset 45 and switched gate 45 on.
 *
 * Return: 0 on success, -1 if the rate gives no valid count.
 */
int tick_init(u32 rate_hz)
{
	static const struct irq_line line = {
		.mode = IRQ_MODE_IRQ,
		.prio = TIMER0_PRIO,
		.trigger = IRQ_TRIGGER_LEVEL,
		.handler = tick_irq,
	};
	u32 count = rate_hz / (1000000 / TICK_US);

	if (count < 2)
		return -1;
	count--;

	writel(0, TIMER0_BASE + TIMER_LOAD);
	writel(TIMER_CTRL_TICK, TIMER0_BASE + TIMER_CONTROL);
	writel(0, TIMER0_BASE + TIMER_INTCLR);
	writel(0, TIMER0_BASE + TIMER_BGLOAD);

	if (irq_setup(IRQ_LINE_TIMER0, &line))
		return -1;

	writel(count, TIMER0_BASE + TIMER_LOAD);
	writel(count, TIMER0_BASE + TIMER_BGLOAD);
	writel(TIMER_CTRL_TICK | TIMER_CTRL_ENABLE,
	       TIMER0_BASE + TIMER_CONTROL);
	irq_enable(IRQ_LINE_TIMER0);

	return 0;
}

/**
 * tick_count() - number of ticks since tick_init()
 *
 * Return: the count.
 */
u32 tick_count(void)
{
	return tick_counter;
}
