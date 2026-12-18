/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_EVENT_H
#define UCSS_EVENT_H

#include <ucss/types.h>

enum event_id {
	EVENT_PCM,
	EVENT_RPMSG,
	EVENT_VOICE,
	EVENT_TICK,
	EVENT_SELFTEST,
	EVENT_CRASH_TEST,
	EVENT_AEC,
	EVENT_NUM,
};

typedef void (*event_handler_t)(void *arg);

int event_register(enum event_id event, event_handler_t handler, void *arg);
void event_post(enum event_id event);
void event_loop(void) __noreturn;

#endif
