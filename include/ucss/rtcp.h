/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_RTCP_H
#define UCSS_RTCP_H

#include <ucss/types.h>

#define RTCP_PACKET_MAX		128

struct rtcp_report {
	u32 ssrc;
	u32 lost;
	u32 seq_ext;
	u32 jitter;
	u32 lsr;
	u32 dlsr;
	u8 fraction;
};

struct rtcp_packet {
	u32 ssrc;
	u32 ntp_sec;
	u32 ntp_frac;
	u32 rtp_ts;
	u32 pkts;
	u32 bytes;
	struct rtcp_report report;
	const char *cname;
	bool sender;
	bool has_report;
	bool bye;
};

struct rtcp_info {
	u32 sr_ssrc;
	u32 sr_ntp_mid;
	u32 lsr;
	u32 dlsr;
	bool sr;
	bool report;
};

unsigned int rtcp_build(u8 *buf, const struct rtcp_packet *p);
bool rtcp_parse(const u8 *buf, unsigned int len, u32 local_ssrc,
		struct rtcp_info *info);

#endif
