/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_JBUF_H
#define UCSS_JBUF_H

#include <ucss/types.h>

#define JBUF_FRAME_BYTES	80
#define JBUF_ENTRIES		20
#define JBUF_PT_CN		13
#define JBUF_CN_BYTES_MAX	10

enum jbuf_result {
	JBUF_SPEECH,
	JBUF_COMFORT_NOISE,
	JBUF_ERASURE,
};

struct jbuf_pkt {
	u32 ts;
	u8 pt;
	u8 len;
	u8 data[JBUF_FRAME_BYTES];
};

struct jbuf_request {
	bool valid;
	bool insert;
	u32 gap;
};

struct jbuf_stats {
	u32 played;
	u32 erasures;
	u32 late_discarded;
	u32 late_held;
	u32 duplicates;
	u32 restarts;
	u32 resyncs;
	u32 dropped;
	u32 shrinks;
	u32 grows;
	u32 guards;
};

struct jbuf {
	struct jbuf_pkt queue[JBUF_ENTRIES];
	struct jbuf_pkt hold[JBUF_ENTRIES];
	unsigned int depth;
	unsigned int hold_depth;
	u32 frame_ts;
	u32 playout;
	u32 delivered;
	unsigned int erasure_run;
	unsigned int rate_factor;
	unsigned int depth_min;
	unsigned int depth_max;
	unsigned int late;
	unsigned int pulls;
	unsigned int low_count;
	unsigned int high_count;
	unsigned int grow_return;
	u16 seq_last;
	bool seq_valid;
	bool out_of_order;
	bool depth_min_valid;
	bool grow_second;
	bool started;
	bool delivered_valid;
	bool silence;
	struct jbuf_stats stats;
};

void jbuf_init(struct jbuf *jb, u32 frame_ts, unsigned int rate_factor);
void jbuf_put(struct jbuf *jb, u32 ts, u16 seq, u8 pt, const u8 *data,
	      unsigned int len);
enum jbuf_result jbuf_pull(struct jbuf *jb, struct jbuf_pkt *pkt,
			   struct jbuf_request *req);

#endif
