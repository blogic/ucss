// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/aec.h>
#include <ucss/board.h>
#include <ucss/cpu.h>
#include <ucss/ctrl.h>
#include <ucss/event.h>
#include <ucss/irq.h>
#include <ucss/log.h>
#include <ucss/pcm.h>
#include <ucss/rpmsg.h>
#include <ucss/rsc.h>
#include <ucss/sec.h>
#include <ucss/time.h>
#include <ucss/version.h>
#include <ucss/voice.h>

#define DTCM_DATA_MARKER	0x44544d43
#define TICK_LOG_PERIOD		10000
#define SW2_PRIO		3
#define SW2_WAIT_LOOPS		10000
#define RTC_LOOPS		1000000

static volatile u32 dtcm_data = DTCM_DATA_MARKER;
static volatile bool sw2_seen;
static u32 tick_rtc_last;

static void cpu_info_log(void)
{
	log_printf("cpu: id %08x cache %08x tcm %08x ctrl %08x\n",
		   cp15_id_read(), cp15_cache_type_read(),
		   cp15_tcm_status_read(), cp15_control_read());
	log_printf("cpu: itcm region %08x dtcm region %08x\n",
		   cp15_itcm_region_read(), cp15_dtcm_region_read());
	log_printf("dtcm: data at %p %s\n", (void *)&dtcm_data,
		   dtcm_data == DTCM_DATA_MARKER ? "ok" : "wrong");
}

static void sw2_irq(unsigned int line, void *arg)
{
	(void)line;
	(void)arg;
	sw2_seen = true;
}

static void irq_selftest(void)
{
	static const struct irq_line line = {
		.mode = IRQ_MODE_IRQ,
		.prio = SW2_PRIO,
		.trigger = IRQ_TRIGGER_LEVEL,
		.handler = sw2_irq,
	};

	volatile u32 wait;

	irq_setup(IRQ_LINE_SW2, &line);
	irq_sw2_raise();
	for (wait = 0; wait < SW2_WAIT_LOOPS && !sw2_seen; wait++)
		;

	log_printf("irq: software line 31 %s, count %u, spurious %u\n",
		   sw2_seen ? "ok" : "missing", irq_count(IRQ_LINE_SW2),
		   irq_spurious_count());
}

static void rtc_selftest(void)
{
	volatile u32 i;
	u32 start = rtc_read();

	for (i = 0; i < RTC_LOOPS; i++)
		;

	log_printf("rtc: %u us for %u loops\n", rtc_read() - start,
		   RTC_LOOPS);
}

static void selftest_run(void *arg)
{
	(void)arg;

	irq_selftest();
	rtc_selftest();

	if (UCSS_CRASH_TEST)
		event_post(EVENT_CRASH_TEST);
}

static void tick_run(void *arg)
{
	u32 ticks = tick_count();
	u32 now;

	(void)arg;
	if (ticks % TICK_LOG_PERIOD)
		return;

	now = rtc_read();
	log_printf("tick: %u, %u us since the last report\n", ticks,
		   now - tick_rtc_last);
	tick_rtc_last = now;
}

static void crash_test_run(void *arg)
{
	(void)arg;
	log_printf("crash: test, undefined instruction\n");
	asm volatile(".word 0xe7f000f0");
}

static void tick_start(void)
{
	u32 rate = rsc_clock_rate(RSC_CLOCK_TIMER0);

	if (!rate) {
		log_printf("tick: no timer clock from the host\n");
		return;
	}

	tick_rtc_last = rtc_read();
	if (tick_init(rate))
		log_printf("tick: bad timer rate %u\n", rate);
	else
		log_printf("tick: %u us from a %u Hz clock\n", TICK_US, rate);
}

/**
 * main() - firmware entry point, called from the reset vector in SVC mode
 *
 * Return: never returns.
 */
int main(void)
{
	log_init(UCSS_UART);
	log_printf("ucss %s\n", ucss_version);
	cpu_info_log();

	board_mmu_init();
	log_printf("mmu: on, ctrl %08x\n", cp15_control_read());
	log_printf("rsc: %s\n", rsc_valid() ? "resource table loaded" :
		   "no resource table");

	irq_init();
	sec_init();
	rpmsg_init();
	ctrl_init();
	tick_start();
	aec_init();
	voice_init();
	pcm_init();

	event_register(EVENT_TICK, tick_run, NULL);
	event_register(EVENT_SELFTEST, selftest_run, NULL);
	event_register(EVENT_CRASH_TEST, crash_test_run, NULL);
	event_post(EVENT_SELFTEST);
	event_post(EVENT_RPMSG);

	event_loop();
}
