// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/event.h>
#include <ucss/log.h>
#include <ucss/rpmsg.h>
#include <ucss/rsc.h>
#include <ucss/sec.h>
#include <ucss/string.h>

#define RPMSG_ADDR_BASE		0x400
#define RPMSG_NS_ADDR		53
#define RPMSG_NS_CREATE		0
#define RPMSG_NAME_SIZE		32

#define VRING_AVAIL_F_NO_INTERRUPT	1

struct rpmsg_hdr {
	u32 src;
	u32 dst;
	u32 reserved;
	u16 len;
	u16 flags;
	u8 data[];
} __attribute__((packed));

struct rpmsg_ns_msg {
	char name[RPMSG_NAME_SIZE];
	u32 addr;
	u32 flags;
} __attribute__((packed));

struct vring_desc {
	u64 addr;
	u32 len;
	u16 flags;
	u16 next;
} __attribute__((packed));

struct vring_used_elem {
	u32 id;
	u32 len;
} __attribute__((packed));

struct vq {
	volatile struct vring_desc *desc;
	volatile u16 *avail;
	volatile u16 *used;
	volatile struct vring_used_elem *used_ring;
	u32 num;
	u32 notifyid;
	u16 last_avail;
};

static struct vq vq_tx;
static struct vq vq_rx;
static bool rpmsg_link_up;
static struct rpmsg_ept *rpmsg_epts[RPMSG_EPT_MAX];
static unsigned int rpmsg_ept_count;
static struct rpmsg_stats rpmsg_stat;

static void vq_init(struct vq *vq, volatile struct rsc_vring *vring)
{
	uintptr_t base = vring->da;
	uintptr_t used;

	vq->num = vring->num;
	vq->notifyid = vring->notifyid;
	vq->desc = (volatile struct vring_desc *)base;
	vq->avail = (volatile u16 *)(base + vq->num * sizeof(struct vring_desc));
	used = (uintptr_t)&vq->avail[3 + vq->num];
	used = (used + vring->align - 1) & ~(uintptr_t)(vring->align - 1);
	vq->used = (volatile u16 *)used;
	vq->used_ring = (volatile struct vring_used_elem *)(used + 4);
	vq->last_avail = 0;
}

static bool vq_get(struct vq *vq, u16 *head, void **buf, u32 *len)
{
	volatile struct vring_desc *desc;

	if (vq->last_avail == vq->avail[1])
		return false;

	*head = vq->avail[2 + vq->last_avail % vq->num];
	vq->last_avail++;

	desc = &vq->desc[*head % vq->num];
	*buf = (void *)(uintptr_t)desc->addr;
	*len = desc->len;

	return true;
}

static void vq_put(struct vq *vq, u16 head, u32 len)
{
	u16 idx = vq->used[1];

	vq->used_ring[idx % vq->num].id = head;
	vq->used_ring[idx % vq->num].len = len;
	asm volatile("" ::: "memory");
	vq->used[1] = idx + 1;
}

static void vq_notify(struct vq *vq)
{
	if (vq->avail[0] & VRING_AVAIL_F_NO_INTERRUPT)
		return;

	rpmsg_stat.kicks++;
	sec_send(SEC_MSG_VQ, vq->notifyid);
}

static int rpmsg_raw_send(u32 src, u32 dst, const void *data, u32 len)
{
	struct rpmsg_hdr *hdr;
	void *buf;
	u32 size;
	u16 head;

	if (!rpmsg_link_up || len > RPMSG_PAYLOAD_MAX)
		return -1;

	if (!vq_get(&vq_tx, &head, &buf, &size) ||
	    size < RPMSG_HDR_SIZE + len) {
		rpmsg_stat.drop++;
		return -1;
	}

	hdr = buf;
	hdr->src = src;
	hdr->dst = dst;
	hdr->reserved = 0;
	hdr->len = len;
	hdr->flags = 0;
	memcpy(hdr->data, data, len);

	vq_put(&vq_tx, head, RPMSG_HDR_SIZE + len);
	vq_notify(&vq_tx);
	rpmsg_stat.tx++;

	return 0;
}

static void rpmsg_ept_announce(struct rpmsg_ept *ept)
{
	struct rpmsg_ns_msg ns;

	memset(&ns, 0, sizeof(ns));
	memcpy(ns.name, ept->name, strlen(ept->name) < RPMSG_NAME_SIZE ?
	       strlen(ept->name) : RPMSG_NAME_SIZE - 1);
	ns.addr = ept->addr;
	ns.flags = RPMSG_NS_CREATE;

	if (rpmsg_raw_send(ept->addr, RPMSG_NS_ADDR, &ns, sizeof(ns)))
		log_printf("rpmsg: announce of %s failed\n", ept->name);
}

static bool rpmsg_link_check(void)
{
	volatile struct rsc_vdev *vdev;
	unsigned int i;

	if (rpmsg_link_up)
		return true;

	if (!rsc_valid())
		return false;

	vdev = rsc_vdev_get();
	if (!(vdev->status & VIRTIO_STATUS_DRIVER_OK))
		return false;

	vq_init(&vq_tx, &vdev->vring[RSC_VRING_TX]);
	vq_init(&vq_rx, &vdev->vring[RSC_VRING_RX]);
	rpmsg_link_up = true;

	log_printf("rpmsg: up, vring %08x %08x, %u entries\n",
		   vdev->vring[RSC_VRING_TX].da, vdev->vring[RSC_VRING_RX].da,
		   vq_tx.num);

	for (i = 0; i < rpmsg_ept_count; i++)
		rpmsg_ept_announce(rpmsg_epts[i]);

	return true;
}

static struct rpmsg_ept *rpmsg_ept_find(u32 addr)
{
	unsigned int i;

	for (i = 0; i < rpmsg_ept_count; i++)
		if (rpmsg_epts[i]->addr == addr)
			return rpmsg_epts[i];

	return NULL;
}

static void rpmsg_deliver(const void *buf, u32 len)
{
	const struct rpmsg_hdr *hdr = buf;
	struct rpmsg_ept *ept;

	if (len < RPMSG_HDR_SIZE || hdr->len > len - RPMSG_HDR_SIZE) {
		rpmsg_stat.drop++;
		return;
	}

	ept = rpmsg_ept_find(hdr->dst);
	if (!ept) {
		rpmsg_stat.drop++;
		return;
	}

	rpmsg_stat.rx++;
	ept->cb(ept, hdr->src, hdr->data, hdr->len);
}

static void rpmsg_poll(void *arg)
{
	unsigned int served = 0;
	void *buf;
	u32 len;
	u16 head;

	(void)arg;

	if (!rpmsg_link_check())
		return;

	while (vq_get(&vq_rx, &head, &buf, &len)) {
		rpmsg_deliver(buf, len);
		vq_put(&vq_rx, head, len);
		served++;
	}

	if (served)
		vq_notify(&vq_rx);
}

static void rpmsg_kick(unsigned int msg, u32 val, void *arg)
{
	(void)msg;
	(void)val;
	(void)arg;

	event_post(EVENT_RPMSG);
}

/**
 * rpmsg_init() - start the rpmsg transport over the resource table vdev
 *
 * The link comes up at the first kick after the host set DRIVER_OK.
 */
void rpmsg_init(void)
{
	event_register(EVENT_RPMSG, rpmsg_poll, NULL);
	sec_rx_register(SEC_MSG_VQ, rpmsg_kick, NULL);
}

/**
 * rpmsg_ept_register() - add an endpoint and announce it to the host
 * @ept: endpoint with name and callback; the address is assigned here
 *
 * Must run from the event loop or before it starts.
 *
 * Return: 0 on success, -1 if the endpoint table is full.
 */
int rpmsg_ept_register(struct rpmsg_ept *ept)
{
	if (rpmsg_ept_count >= RPMSG_EPT_MAX)
		return -1;

	ept->addr = RPMSG_ADDR_BASE + rpmsg_ept_count;
	rpmsg_epts[rpmsg_ept_count++] = ept;

	if (rpmsg_link_up)
		rpmsg_ept_announce(ept);

	return 0;
}

/**
 * rpmsg_send() - send a message from an endpoint to a host address
 * @ept: source endpoint
 * @dst: destination address on the host
 * @data: payload
 * @len: payload length, at most RPMSG_PAYLOAD_MAX
 *
 * Must run from the event loop, not from IRQ or FIQ mode.
 *
 * Return: 0 on success, -1 if the link is down, the payload is too long or
 * the host has no free buffer.
 */
int rpmsg_send(struct rpmsg_ept *ept, u32 dst, const void *data, u32 len)
{
	return rpmsg_raw_send(ept->addr, dst, data, len);
}

/**
 * rpmsg_ready() - tell whether the rpmsg link is up
 *
 * Return: true after the host set DRIVER_OK and the vrings are set up.
 */
bool rpmsg_ready(void)
{
	return rpmsg_link_up;
}

/**
 * rpmsg_stats_get() - counters of the rpmsg transport
 *
 * Return: the counters.
 */
const struct rpmsg_stats *rpmsg_stats_get(void)
{
	return &rpmsg_stat;
}
