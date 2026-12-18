// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/be.h>
#include <ucss/rtcp.h>
#include <ucss/string.h>

#define RTCP_VERSION		0x80
#define RTCP_VERSION_MASK	0xc0
#define RTCP_COUNT_MASK		0x1f
#define RTCP_PT_SR		200
#define RTCP_PT_RR		201
#define RTCP_PT_SDES		202
#define RTCP_PT_BYE		203
#define RTCP_SDES_CNAME		1
#define RTCP_WORD		4
#define RTCP_HDR		4
#define RTCP_SSRC		4
#define RTCP_SENDER_INFO	20
#define RTCP_REPORT		24
#define RTCP_REPORT_LSR		16
#define RTCP_REPORT_DLSR	20
#define RTCP_LOST_MASK		0xffffff
#define RTCP_FRACTION_SHIFT	24
#define RTCP_NTP_MID_SHIFT	16

static unsigned int rtcp_hdr_put(u8 *buf, unsigned int count, u8 pt,
				 unsigned int len)
{
	buf[0] = RTCP_VERSION | count;
	buf[1] = pt;
	be16_put(buf + 2, len / RTCP_WORD - 1);

	return len;
}

static unsigned int rtcp_report_put(u8 *buf, const struct rtcp_packet *p)
{
	const struct rtcp_report *r = &p->report;
	unsigned int pos = RTCP_HDR;

	be32_put(buf + pos, p->ssrc);
	pos += RTCP_SSRC;

	if (p->sender) {
		be32_put(buf + pos, p->ntp_sec);
		be32_put(buf + pos + 4, p->ntp_frac);
		be32_put(buf + pos + 8, p->rtp_ts);
		be32_put(buf + pos + 12, p->pkts);
		be32_put(buf + pos + 16, p->bytes);
		pos += RTCP_SENDER_INFO;
	}

	if (p->has_report) {
		be32_put(buf + pos, r->ssrc);
		be32_put(buf + pos + 4, (u32)r->fraction << RTCP_FRACTION_SHIFT |
					(r->lost & RTCP_LOST_MASK));
		be32_put(buf + pos + 8, r->seq_ext);
		be32_put(buf + pos + 12, r->jitter);
		be32_put(buf + pos + RTCP_REPORT_LSR, r->lsr);
		be32_put(buf + pos + RTCP_REPORT_DLSR, r->dlsr);
		pos += RTCP_REPORT;
	}

	return rtcp_hdr_put(buf, p->has_report, p->sender ? RTCP_PT_SR : RTCP_PT_RR, pos);
}

static unsigned int rtcp_sdes_put(u8 *buf, const struct rtcp_packet *p)
{
	unsigned int n = strlen(p->cname);
	unsigned int pos = RTCP_HDR + RTCP_SSRC, end;

	be32_put(buf + RTCP_HDR, p->ssrc);
	buf[pos++] = RTCP_SDES_CNAME;
	buf[pos++] = n;
	memcpy(buf + pos, p->cname, n);
	pos += n;

	end = (pos + RTCP_WORD) / RTCP_WORD * RTCP_WORD;
	memset(buf + pos, 0, end - pos);

	return rtcp_hdr_put(buf, 1, RTCP_PT_SDES, end);
}

static unsigned int rtcp_bye_put(u8 *buf, const struct rtcp_packet *p)
{
	be32_put(buf + RTCP_HDR, p->ssrc);

	return rtcp_hdr_put(buf, 1, RTCP_PT_BYE, RTCP_HDR + RTCP_SSRC);
}

/**
 * rtcp_build() - build a compound RTCP packet of RFC 3550
 * @buf: takes the packet, RTCP_PACKET_MAX bytes
 * @p: the values of the packet
 *
 * The packet holds a sender report or a receiver report with one report block
 * at most, a source description with the CNAME, and a BYE if @p asks for it.
 *
 * Return: length of the packet in bytes.
 */
unsigned int rtcp_build(u8 *buf, const struct rtcp_packet *p)
{
	unsigned int len = rtcp_report_put(buf, p);

	len += rtcp_sdes_put(buf + len, p);
	if (p->bye)
		len += rtcp_bye_put(buf + len, p);

	return len;
}

static void rtcp_reports_scan(const u8 *blocks, unsigned int count,
			      u32 local_ssrc, struct rtcp_info *info)
{
	unsigned int i;

	for (i = 0; i < count; i++, blocks += RTCP_REPORT) {
		if (be32_get(blocks) != local_ssrc)
			continue;
		info->report = true;
		info->lsr = be32_get(blocks + RTCP_REPORT_LSR);
		info->dlsr = be32_get(blocks + RTCP_REPORT_DLSR);
	}
}

static void rtcp_part_scan(const u8 *part, unsigned int len, u32 local_ssrc,
			   struct rtcp_info *info)
{
	unsigned int count = part[0] & RTCP_COUNT_MASK;
	unsigned int pos = RTCP_HDR + RTCP_SSRC;

	if (part[1] != RTCP_PT_SR && part[1] != RTCP_PT_RR)
		return;
	if (part[1] == RTCP_PT_SR)
		pos += RTCP_SENDER_INFO;
	if (len < pos + count * RTCP_REPORT)
		return;

	if (part[1] == RTCP_PT_SR) {
		info->sr = true;
		info->sr_ssrc = be32_get(part + RTCP_HDR);
		info->sr_ntp_mid = be32_get(part + RTCP_HDR + RTCP_SSRC) << RTCP_NTP_MID_SHIFT |
				   be32_get(part + RTCP_HDR + RTCP_SSRC + 4) >> RTCP_NTP_MID_SHIFT;
	}
	rtcp_reports_scan(part + pos, count, local_ssrc, info);
}

/**
 * rtcp_parse() - read the reports of a received compound RTCP packet
 * @buf: the packet
 * @len: length of the packet in bytes
 * @local_ssrc: SSRC of the local sender
 * @info: takes the time of a sender report and the report block that names
 *	  @local_ssrc
 *
 * Return: true if each part of the packet has a valid header.
 */
bool rtcp_parse(const u8 *buf, unsigned int len, u32 local_ssrc,
		struct rtcp_info *info)
{
	unsigned int pos = 0, part;

	memset(info, 0, sizeof(*info));
	while (pos < len) {
		if (len - pos < RTCP_HDR + RTCP_SSRC ||
		    (buf[pos] & RTCP_VERSION_MASK) != RTCP_VERSION)
			return false;
		part = (be16_get(buf + pos + 2) + 1) * RTCP_WORD;
		if (part > len - pos)
			return false;
		rtcp_part_scan(buf + pos, part, local_ssrc, info);
		pos += part;
	}

	return true;
}
