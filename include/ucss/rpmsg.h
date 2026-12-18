/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_RPMSG_H
#define UCSS_RPMSG_H

#include <ucss/types.h>

#define RPMSG_BUF_SIZE		512
#define RPMSG_HDR_SIZE		16
#define RPMSG_PAYLOAD_MAX	(RPMSG_BUF_SIZE - RPMSG_HDR_SIZE)
#define RPMSG_EPT_MAX		8

struct rpmsg_ept;

typedef void (*rpmsg_cb_t)(struct rpmsg_ept *ept, u32 src, const void *data,
			   u32 len);

struct rpmsg_ept {
	const char *name;
	rpmsg_cb_t cb;
	void *priv;
	u32 addr;
};

struct rpmsg_stats {
	u32 rx;
	u32 tx;
	u32 drop;
	u32 kicks;
};

void rpmsg_init(void);
int rpmsg_ept_register(struct rpmsg_ept *ept);
int rpmsg_send(struct rpmsg_ept *ept, u32 dst, const void *data, u32 len);
bool rpmsg_ready(void);
const struct rpmsg_stats *rpmsg_stats_get(void);

#endif
