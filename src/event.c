// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/cpu.h>
#include <ucss/event.h>

struct event_action {
	event_handler_t handler;
	void *arg;
};

static struct event_action event_table[EVENT_NUM];
static volatile u32 event_pending;

/**
 * event_register() - attach a handler to an event
 * @event: event number; a lower number runs first
 * @handler: function the event loop calls
 * @arg: argument for @handler
 *
 * Return: 0 on success, -1 if @event is out of range or in use.
 */
int event_register(enum event_id event, event_handler_t handler, void *arg)
{
	if (event >= EVENT_NUM || event_table[event].handler)
		return -1;

	event_table[event].handler = handler;
	event_table[event].arg = arg;

	return 0;
}

/**
 * event_post() - mark an event as pending
 * @event: event number
 *
 * Safe to call from IRQ mode, FIQ mode and event handlers. An event posted
 * again before its handler runs runs once.
 */
void event_post(enum event_id event)
{
	u32 flags;

	if (event >= EVENT_NUM)
		return;

	flags = cpu_irq_save();
	event_pending |= BIT(event);
	cpu_irq_restore(flags);
}

static int event_next(void)
{
	u32 flags = cpu_irq_save();
	u32 pending = event_pending;
	int event = -1;

	if (pending) {
		event = __builtin_ctz(pending);
		event_pending = pending & ~BIT(event);
	} else {
		cpu_wfi();
	}

	cpu_irq_restore(flags);

	return event;
}

/**
 * event_loop() - unmask interrupts and run pending event handlers for ever
 *
 * Runs the pending event with the lowest number, one at a time, each to its
 * end. With no pending event the core waits for an interrupt.
 */
void event_loop(void)
{
	struct event_action *action;
	int event;

	cpu_irq_enable();

	for (;;) {
		event = event_next();
		if (event < 0)
			continue;

		action = &event_table[event];
		if (action->handler)
			action->handler(action->arg);
	}
}
