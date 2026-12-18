// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/drc.c"
#include "../src/dtmf.c"
#include "../src/eq.c"
#include "../src/g711.c"
#include "../src/g722.c"
#include "../src/jbuf.c"
#include "../src/plc.c"
#include "../src/rate.c"
#include "../src/rtcp.c"
#include "../src/tone.c"
#include "../src/tsm.c"
#include "../src/voice.c"

#define TEST_SECONDS		30
#define TEST_TICK_HZ		8000
#define TEST_TICK_US		125
#define TEST_PTIME_MS		20
#define TEST_PT			0
#define TEST_TONE_HZ		1000.0
#define TEST_TONE_AMP		3277.0
#define TEST_SSRC		0x12345678u
#define TEST_LOCAL_SSRC		0xabcdef01u
#define TEST_NTP_SEC		3973000000u
#define TEST_RTCP_PT_BYE	203
#define TEST_QUEUE		64
#define TEST_WAV_HEADER		44
#define TEST_VOLUME_UNITY	6
#define TEST_PT_EVENT		101
#define TEST_EVENT		5
#define TEST_EVENT_MS		200
#define TEST_EVENT_TICK		(5 * TEST_TICK_HZ)

struct test_pkt {
	u32 due_us;
	u32 len;
	u8 data[RPMSG_PAYLOAD_MAX];
};

static struct test_pkt test_queue[TEST_QUEUE];
static event_handler_t test_handler;
static bool test_pending;
static u32 test_now_us;
static FILE *test_tx_wav;
static u32 test_tx_packets;
static u32 test_tx_breaks;
static u16 test_tx_seq;
static u32 test_tx_ts;
static struct ucss_voice_stats test_stats;
static u32 test_rtcp_packets;
static u32 test_rtcp_valid;
static u32 test_rtcp_senders;
static bool test_rtcp_bye;
static u8 test_rtcp_reply[RTCP_PACKET_MAX];
static u32 test_rtcp_reply_len;
static u32 test_event_packets;
static u32 test_event_ends;
static u32 test_event_ts;
static u32 test_event_duration;

int event_register(enum event_id event, event_handler_t handler, void *arg)
{
	(void)event;
	(void)arg;
	test_handler = handler;

	return 0;
}

void event_post(enum event_id event)
{
	(void)event;
	test_pending = true;
}

u32 time_us(void)
{
	return test_now_us;
}

void aec_reset(void)
{
}

void aec_restart(void)
{
}

void aec_adapt_set(bool on)
{
	(void)on;
}

int rpmsg_ept_register(struct rpmsg_ept *ept)
{
	(void)ept;

	return 0;
}

static void test_wav_header(FILE *f, u32 rate, u32 samples)
{
	u32 bytes = samples * 2, v32;
	u16 v16;

	fwrite("RIFF", 1, 4, f);
	v32 = 36 + bytes;
	fwrite(&v32, 4, 1, f);
	fwrite("WAVEfmt ", 1, 8, f);
	v32 = 16;
	fwrite(&v32, 4, 1, f);
	v16 = 1;
	fwrite(&v16, 2, 1, f);
	fwrite(&v16, 2, 1, f);
	fwrite(&rate, 4, 1, f);
	v32 = rate * 2;
	fwrite(&v32, 4, 1, f);
	v16 = 2;
	fwrite(&v16, 2, 1, f);
	v16 = 16;
	fwrite(&v16, 2, 1, f);
	fwrite("data", 1, 4, f);
	fwrite(&bytes, 4, 1, f);
}

static void test_tx_rtp(const u8 *rtp, u32 len)
{
	u16 seq = be16_get(rtp + 2);
	u32 ts = be32_get(rtp + 4), i, due;
	bool marker = rtp[1] & VOICE_RTP_MARKER;
	s16 sample;

	if (!test_tx_packets)
		test_tx_ts = ts;
	due = test_tx_ts + test_tx_packets * TEST_PTIME_MS * 8;
	if (test_tx_packets && seq != (u16)(test_tx_seq + 1))
		test_tx_breaks++;
	test_tx_seq = seq;
	test_tx_packets++;

	if ((rtp[1] & VOICE_RTP_PT_MASK) == TEST_PT_EVENT) {
		if (!test_event_packets)
			test_event_ts = due;
		if (ts != test_event_ts || marker != !test_event_packets ||
		    rtp[VOICE_RTP_HDR] != TEST_EVENT)
			test_tx_breaks++;
		test_event_packets++;
		test_event_ends += !!(rtp[VOICE_RTP_HDR + 1] & VOICE_EVENT_END);
		test_event_duration = be16_get(rtp + VOICE_RTP_HDR + 2);
		return;
	}

	if (ts != due || marker != (test_tx_packets == 1))
		test_tx_breaks++;

	for (i = VOICE_RTP_HDR; i < len; i++) {
		sample = g711_ulaw_decode(rtp[i]);
		fwrite(&sample, 2, 1, test_tx_wav);
	}
}

static void test_tx_rtcp(const u8 *rtcp, u32 len)
{
	struct rtcp_packet reply = {
		.ssrc = TEST_SSRC,
		.cname = "test",
		.sender = true,
		.has_report = true,
		.report = { .ssrc = TEST_LOCAL_SSRC },
	};
	struct rtcp_info info;

	test_rtcp_packets++;
	test_rtcp_valid += rtcp_parse(rtcp, len, 0, &info);
	test_rtcp_senders += info.sr;
	test_rtcp_bye = rtcp[len - 7] == TEST_RTCP_PT_BYE;
	if (!info.sr)
		return;

	reply.report.lsr = info.sr_ntp_mid;
	test_rtcp_reply_len = rtcp_build(test_rtcp_reply, &reply);
}

int rpmsg_send(struct rpmsg_ept *ept, u32 dst, const void *data, u32 len)
{
	const u8 *p = data;
	struct ucss_voice_hdr hdr;

	(void)ept;
	(void)dst;

	memcpy(&hdr, p, sizeof(hdr));
	if (hdr.type == UCSS_VOICE_RTP)
		test_tx_rtp(p + sizeof(hdr), len - sizeof(hdr));
	if (hdr.type == UCSS_VOICE_RTCP)
		test_tx_rtcp(p + sizeof(hdr), len - sizeof(hdr));
	if (hdr.type == (UCSS_VOICE_STATS | UCSS_VOICE_REPLY))
		memcpy(&test_stats, p + sizeof(hdr) + sizeof(struct ucss_voice_reply),
		       sizeof(test_stats));

	return 0;
}

static void test_command(u8 type, const void *body, u32 len)
{
	u8 buf[RPMSG_PAYLOAD_MAX];
	struct ucss_voice_hdr hdr = { .type = type };

	memcpy(buf, &hdr, sizeof(hdr));
	if (len)
		memcpy(buf + sizeof(hdr), body, len);
	voice_rx(NULL, 0, buf, sizeof(hdr) + len);
}

static void test_packet_queue(u32 index, u32 delay_us)
{
	struct test_pkt *pkt = NULL;
	u32 samples = TEST_PTIME_MS * 8, i, n;
	u8 *rtp;

	for (n = 0; n < TEST_QUEUE && !pkt; n++)
		if (!test_queue[n].len)
			pkt = &test_queue[n];
	if (!pkt)
		return;

	rtp = pkt->data + sizeof(struct ucss_voice_hdr);
	pkt->data[0] = UCSS_VOICE_RTP;
	pkt->data[1] = 0;
	rtp[0] = VOICE_RTP_VERSION << VOICE_RTP_VERSION_SHIFT;
	rtp[1] = TEST_PT;
	be16_put(rtp + 2, index);
	be32_put(rtp + 4, index * samples);
	be32_put(rtp + 8, TEST_SSRC);
	for (i = 0; i < samples; i++)
		rtp[VOICE_RTP_HDR + i] = g711_ulaw_encode(lrint(TEST_TONE_AMP *
			sin(2.0 * M_PI * TEST_TONE_HZ * (index * samples + i) / 8000.0)));

	pkt->len = sizeof(struct ucss_voice_hdr) + VOICE_RTP_HDR + samples;
	pkt->due_us = test_now_us + delay_us;
}

static void test_packets_deliver(void)
{
	unsigned int n;

	for (n = 0; n < TEST_QUEUE; n++) {
		if (!test_queue[n].len || (s32)(test_now_us - test_queue[n].due_us) < 0)
			continue;
		voice_rx(NULL, 0, test_queue[n].data, test_queue[n].len);
		test_queue[n].len = 0;
	}
}

int main(int argc, char **argv)
{
	struct ucss_voice_config cfg = {
		.codec = UCSS_VOICE_CODEC_PCMU,
		.ssrc = TEST_LOCAL_SSRC,
		.rtcp = 1,
		.ntp_sec = TEST_NTP_SEC,
		.cname = "ucss-test",
		.ptime_ms = TEST_PTIME_MS,
		.tx_pt = TEST_PT,
		.rx_pt = TEST_PT,
		.tx_pt_event = TEST_PT_EVENT,
		.rx_pt_event = TEST_PT_EVENT,
	};
	struct ucss_voice_dtmf dtmf = {
		.event = TEST_EVENT,
		.volume = 10,
		.duration_ms = TEST_EVENT_MS,
	};
	unsigned int jitter_ms = argc > 3 ? atoi(argv[3]) : 0;
	unsigned int loss_pct = argc > 4 ? atoi(argv[4]) : 0;
	int drift_ppm = argc > 5 ? atoi(argv[5]) : 0;
	u32 packet_us = TEST_PTIME_MS * 1000, next_us = 0;
	u32 ticks = TEST_SECONDS * TEST_TICK_HZ, tick, index = 0;
	FILE *ear_wav;

	if (argc < 3)
		return 1;
	ear_wav = fopen(argv[1], "wb");
	test_tx_wav = fopen(argv[2], "wb");
	if (!ear_wav || !test_tx_wav)
		return 1;
	test_wav_header(ear_wav, UCSS_VOICE_RATE, ticks * UCSS_VOICE_TICK_SAMPLES);
	test_wav_header(test_tx_wav, 8000, TEST_SECONDS * 8000);

	srand(5);
	voice_init();
	voice_audio_set(UCSS_PCM_MODE_HANDSET, TEST_VOLUME_UNITY, false);
	test_command(UCSS_VOICE_START, &cfg, sizeof(cfg));

	for (tick = 0; tick < ticks; tick++) {
		s16 ear[UCSS_VOICE_TICK_SAMPLES], spk[UCSS_VOICE_TICK_SAMPLES];
		s16 mic[UCSS_VOICE_TICK_SAMPLES];
		unsigned int i;

		test_now_us = tick * TEST_TICK_US;
		if ((s32)(test_now_us - next_us) >= 0) {
			if ((unsigned int)(rand() % 100) >= loss_pct)
				test_packet_queue(index, jitter_ms ? rand() % (jitter_ms * 1000) : 0);
			index++;
			next_us += packet_us + (s32)packet_us * drift_ppm / 1000000;
		}
		test_packets_deliver();
		if (tick == TEST_EVENT_TICK)
			test_command(UCSS_VOICE_DTMF, &dtmf, sizeof(dtmf));

		for (i = 0; i < UCSS_VOICE_TICK_SAMPLES; i++)
			mic[i] = lrint(TEST_TONE_AMP * sin(2.0 * M_PI * TEST_TONE_HZ *
				(tick * UCSS_VOICE_TICK_SAMPLES + i) / UCSS_VOICE_RATE));
		voice_out_pop(ear, spk);
		voice_mic_push(mic);
		fwrite(ear, sizeof(ear[0]), UCSS_VOICE_TICK_SAMPLES, ear_wav);

		if (test_pending) {
			test_pending = false;
			test_handler(NULL);
		}
		if (test_rtcp_reply_len) {
			test_command(UCSS_VOICE_RTCP, test_rtcp_reply, test_rtcp_reply_len);
			test_rtcp_reply_len = 0;
		}
	}

	test_command(UCSS_VOICE_STATS, NULL, 0);
	printf("sent %u packets, %u header breaks; received %u, lost %u, dropped %u, jitter %u\n",
	       test_tx_packets, test_tx_breaks, test_stats.pkts_recvd,
	       test_stats.pkts_lost, test_stats.pkts_dropped, test_stats.jitter);
	printf("telephone event: %u packets, %u with the end bit, last duration %u\n",
	       test_event_packets, test_event_ends, test_event_duration);
	printf("jitter buffer: %u erasures, %u late, %u duplicates, %u restarts, %u resyncs; %u ear underruns, %u mic overruns\n",
	       test_stats.erasures, test_stats.late, test_stats.duplicates,
	       test_stats.restarts, test_stats.resyncs, test_stats.ear_underruns,
	       test_stats.mic_overruns);

	printf("control: %u shrinks, %u grows, %u guards; time scale: %u operations, %u samples removed, %u inserted\n",
	       voice_streams[0].jb.stats.shrinks, voice_streams[0].jb.stats.grows,
	       voice_streams[0].jb.stats.guards, voice_streams[0].tsm.stats.operations,
	       voice_streams[0].tsm.stats.removed, voice_streams[0].tsm.stats.inserted);

	test_command(UCSS_VOICE_STOP, NULL, 0);
	printf("rtcp: %u packets, %u valid, %u sender reports, BYE in the last %s, round trip %u ms\n",
	       test_rtcp_packets, test_rtcp_valid, test_rtcp_senders,
	       test_rtcp_bye ? "yes" : "no", test_stats.rtt_ms);

	fclose(ear_wav);
	fclose(test_tx_wav);

	return 0;
}
