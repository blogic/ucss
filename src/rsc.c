// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/dclass.h>
#include <ucss/rsc.h>

#define RSC_TABLE_VERSION	1
#define RSC_TABLE_ENTRIES	4

#define LOG_TEXT_ADDR		0x08200010
#define LOG_TEXT_SIZE		(0x4000 - 16)

struct rsc_table {
	u32 ver;
	u32 num;
	u32 reserved[2];
	u32 offset[RSC_TABLE_ENTRIES];

	u32 trace_type;
	struct rsc_trace trace;

	u32 vdev_type;
	struct rsc_vdev vdev;

	u32 clocks_type;
	struct rsc_clocks clocks;

	u32 host_type;
	struct rsc_host host;
} __attribute__((packed));

volatile struct rsc_table rsc_table __section(".resource_table") __aligned(8) = {
	.ver = RSC_TABLE_VERSION,
	.num = RSC_TABLE_ENTRIES,
	.offset = {
		__builtin_offsetof(struct rsc_table, trace_type),
		__builtin_offsetof(struct rsc_table, vdev_type),
		__builtin_offsetof(struct rsc_table, clocks_type),
		__builtin_offsetof(struct rsc_table, host_type),
	},

	.trace_type = RSC_TRACE,
	.trace = {
		.da = LOG_TEXT_ADDR,
		.len = LOG_TEXT_SIZE,
		.name = "ucss",
	},

	.vdev_type = RSC_VDEV,
	.vdev = {
		.id = VIRTIO_ID_RPMSG,
		.dfeatures = BIT(VIRTIO_RPMSG_F_NS),
		.num_of_vrings = 2,
		.vring = {
			{ RSC_ADDR_ANY, RSC_VRING_ALIGN, RSC_VRING_NUM, 0, 0 },
			{ RSC_ADDR_ANY, RSC_VRING_ALIGN, RSC_VRING_NUM, 0, 0 },
		},
	},

	.clocks_type = RSC_VENDOR_CLOCKS,
	.clocks = {
		.num = RSC_CLOCK_NUM,
		.clk = {
			{ RSC_CLOCK_TIMER0, 0 },
			{ RSC_CLOCK_TIMER1, 0 },
			{ RSC_CLOCK_RTC, 0 },
			{ RSC_CLOCK_APU, 0 },
			{ RSC_CLOCK_BMP, 0 },
			{ RSC_CLOCK_DRT, 0 },
			{ RSC_CLOCK_DCLASS, DCLASS_RATE_FALLBACK },
		},
	},

	.host_type = RSC_VENDOR_HOST,
};

/**
 * rsc_valid() - tell whether a remoteproc host loaded the resource table
 *
 * Return: true if the table has the expected version and entry count.
 */
bool rsc_valid(void)
{
	return rsc_table.ver == RSC_TABLE_VERSION &&
	       rsc_table.num == RSC_TABLE_ENTRIES;
}

/**
 * rsc_vdev_get() - the rpmsg virtio device entry of the resource table
 *
 * The host writes the vring addresses and the device status into it.
 *
 * Return: the entry.
 */
volatile struct rsc_vdev *rsc_vdev_get(void)
{
	return &rsc_table.vdev;
}

/**
 * rsc_host_get() - the host entry of the resource table
 *
 * The host writes the range of the memory that it shares with the CSS and
 * the audio path of the board.
 *
 * Return: the entry.
 */
volatile struct rsc_host *rsc_host_get(void)
{
	return &rsc_table.host;
}

/**
 * rsc_clock_rate() - rate of a clock that the host switched on for the CSS
 * @id: clock of the vendor clock resource
 *
 * Return: the rate in Hz, or 0 if the host gave none.
 */
u32 rsc_clock_rate(enum rsc_clock id)
{
	unsigned int i;

	if (!rsc_valid())
		return 0;

	for (i = 0; i < rsc_table.clocks.num && i < RSC_CLOCK_NUM; i++)
		if (rsc_table.clocks.clk[i].id == id)
			return rsc_table.clocks.clk[i].rate;

	return 0;
}
