/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_RSC_H
#define UCSS_RSC_H

#include <ucss/types.h>

#define RSC_TRACE		2
#define RSC_VDEV		3
#define RSC_VENDOR_CLOCKS	128
#define RSC_VENDOR_HOST		129

#define VIRTIO_ID_RPMSG		7
#define VIRTIO_RPMSG_F_NS	0
#define VIRTIO_STATUS_DRIVER_OK	4

#define RSC_ADDR_ANY		0xffffffff
#define RSC_VRING_NUM		32
#define RSC_VRING_ALIGN		16
#define RSC_VRING_TX		0
#define RSC_VRING_RX		1

enum rsc_clock {
	RSC_CLOCK_TIMER0,
	RSC_CLOCK_TIMER1,
	RSC_CLOCK_RTC,
	RSC_CLOCK_APU,
	RSC_CLOCK_BMP,
	RSC_CLOCK_DRT,
	RSC_CLOCK_DCLASS,
	RSC_CLOCK_NUM,
};

struct rsc_trace {
	u32 da;
	u32 len;
	u32 reserved;
	u8 name[32];
} __attribute__((packed));

struct rsc_vring {
	u32 da;
	u32 align;
	u32 num;
	u32 notifyid;
	u32 pa;
} __attribute__((packed));

struct rsc_vdev {
	u32 id;
	u32 notifyid;
	u32 dfeatures;
	u32 gfeatures;
	u32 config_len;
	u8 status;
	u8 num_of_vrings;
	u8 reserved[2];
	struct rsc_vring vring[2];
} __attribute__((packed));

struct rsc_clock_entry {
	u32 id;
	u32 rate;
} __attribute__((packed));

struct rsc_clocks {
	u32 num;
	struct rsc_clock_entry clk[RSC_CLOCK_NUM];
} __attribute__((packed));

enum rsc_audio {
	RSC_AUDIO_CODEC,
	RSC_AUDIO_TDM,
};

struct rsc_host {
	u32 dma_addr;
	u32 dma_size;
	u32 audio;
} __attribute__((packed));

bool rsc_valid(void);
volatile struct rsc_host *rsc_host_get(void);
volatile struct rsc_vdev *rsc_vdev_get(void);
u32 rsc_clock_rate(enum rsc_clock id);

#endif
