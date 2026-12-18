// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/ctrl.h>
#include <ucss/irq.h>
#include <ucss/rpmsg.h>
#include <ucss/string.h>
#include <ucss/time.h>
#include <ucss/version.h>

#define CTRL_EINVAL		(-22)

static u32 ctrl_boot_us;

static u32 ctrl_version_fill(u8 *buf)
{
	struct ucss_ctrl_version ver;

	memset(&ver, 0, sizeof(ver));
	ver.api = UCSS_API_VERSION;
	memcpy(ver.build, ucss_version, strlen(ucss_version) < sizeof(ver.build) ?
	       strlen(ucss_version) : sizeof(ver.build) - 1);
	memcpy(buf, &ver, sizeof(ver));

	return sizeof(ver);
}

static u32 ctrl_stats_fill(u8 *buf)
{
	const struct rpmsg_stats *rs = rpmsg_stats_get();
	struct ucss_ctrl_stats st = {
		.uptime_us = time_us() - ctrl_boot_us,
		.ticks = tick_count(),
		.irq_spurious = irq_spurious_count(),
		.rpmsg_rx = rs->rx,
		.rpmsg_tx = rs->tx,
		.rpmsg_drop = rs->drop,
		.rpmsg_kicks = rs->kicks,
	};

	memcpy(buf, &st, sizeof(st));

	return sizeof(st);
}

static void ctrl_rx(struct rpmsg_ept *ept, u32 src, const void *data, u32 len)
{
	u8 reply[RPMSG_PAYLOAD_MAX];
	struct ucss_ctrl_hdr req, *rsp = (void *)reply;
	const u8 *body = (const u8 *)data + sizeof(req);
	u32 body_len, out = 0;

	if (len < sizeof(req))
		return;

	memcpy(&req, data, sizeof(req));
	body_len = len - sizeof(req);

	rsp->type = req.type | UCSS_CTRL_REPLY;
	rsp->seq = req.seq;
	rsp->status = 0;

	switch (req.type) {
	case UCSS_CTRL_VERSION:
		out = ctrl_version_fill(reply + sizeof(*rsp));
		break;
	case UCSS_CTRL_PING:
		out = body_len;
		memcpy(reply + sizeof(*rsp), body, body_len);
		break;
	case UCSS_CTRL_STATS:
		out = ctrl_stats_fill(reply + sizeof(*rsp));
		break;
	default:
		rsp->status = CTRL_EINVAL;
		break;
	}

	rpmsg_send(ept, src, reply, sizeof(*rsp) + out);
}

static void raw_rx(struct rpmsg_ept *ept, u32 src, const void *data, u32 len)
{
	rpmsg_send(ept, src, data, len);
}

static struct rpmsg_ept ctrl_ept = {
	.name = UCSS_CTRL_NAME,
	.cb = ctrl_rx,
};

static struct rpmsg_ept raw_ept = {
	.name = "rpmsg-raw",
	.cb = raw_rx,
};

/**
 * ctrl_init() - register the control endpoint and the raw echo endpoint
 */
void ctrl_init(void)
{
	ctrl_boot_us = time_us();
	rpmsg_ept_register(&ctrl_ept);
	rpmsg_ept_register(&raw_ept);
}
