/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_CTRL_H
#define UCSS_CTRL_H

#include <ucss/types.h>

#define UCSS_CTRL_NAME		"ucss-ctrl"
#define UCSS_API_VERSION	1

#define UCSS_CTRL_REPLY		0x8000

enum ucss_ctrl_type {
	UCSS_CTRL_VERSION = 1,
	UCSS_CTRL_PING = 2,
	UCSS_CTRL_STATS = 3,
};

struct ucss_ctrl_hdr {
	u16 type;
	u16 seq;
	s32 status;
} __attribute__((packed));

struct ucss_ctrl_version {
	u32 api;
	char build[32];
} __attribute__((packed));

struct ucss_ctrl_stats {
	u32 uptime_us;
	u32 ticks;
	u32 irq_spurious;
	u32 rpmsg_rx;
	u32 rpmsg_tx;
	u32 rpmsg_drop;
	u32 rpmsg_kicks;
} __attribute__((packed));

void ctrl_init(void);

#endif
