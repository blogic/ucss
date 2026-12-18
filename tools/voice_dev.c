// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <linux/dvf99_voice.h>

#define DEV_PATH		"/dev/css-voice"
#define PTIME_MS		20
#define PT_PCMU			0
#define PT_EVENT		101
#define RTP_HDR			12
#define FRAME_SAMPLES		(PTIME_MS * 8)
#define TONE_HZ			1000.0
#define TONE_AMP		3277.0
#define ULAW_BIAS		0x84
#define ULAW_CLIP		32635
#define ULAW_SILENCE		0xff
#define NS_PER_MS		1000000L
#define MS_PER_S		1000

static uint8_t ulaw_encode(int sample)
{
	int mag = sample < 0 ? ~sample : sample, seg = 7, mask = 0x4000;
	int sign = sample < 0 ? 0x80 : 0;

	if (mag > ULAW_CLIP)
		mag = ULAW_CLIP;
	mag += ULAW_BIAS;
	for (; seg && !(mag & mask); seg--)
		mask >>= 1;

	return ~(sign | seg << 4 | ((mag >> (seg + 3)) & 0x0f));
}

static uint64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (uint64_t)ts.tv_sec * MS_PER_S + ts.tv_nsec / NS_PER_MS;
}

static void payload_fill(FILE *play, uint8_t *payload, uint32_t ts)
{
	unsigned int i;

	if (play) {
		memset(payload, ULAW_SILENCE, FRAME_SAMPLES);
		if (fread(payload, 1, FRAME_SAMPLES, play) < FRAME_SAMPLES)
			clearerr(play);
		return;
	}

	for (i = 0; i < FRAME_SAMPLES; i++)
		payload[i] = ulaw_encode(lrint(TONE_AMP *
			sin(2.0 * M_PI * TONE_HZ * (ts + i) / 8000.0)));
}

static void packet_write(int fd, FILE *play, unsigned int index)
{
	uint8_t buf[sizeof(struct dvf99_voice_pkt) + RTP_HDR + FRAME_SAMPLES];
	struct dvf99_voice_pkt *pkt = (struct dvf99_voice_pkt *)buf;
	uint8_t *rtp = pkt->data;
	uint32_t ts = index * FRAME_SAMPLES;

	memset(buf, 0, sizeof(buf));
	pkt->type = DVF99_VOICE_PKT_RTP;
	pkt->time_ms = now_ms();
	rtp[0] = 0x80;
	rtp[1] = PT_PCMU;
	rtp[2] = index >> 8;
	rtp[3] = index;
	rtp[4] = ts >> 24;
	rtp[5] = ts >> 16;
	rtp[6] = ts >> 8;
	rtp[7] = ts;
	rtp[11] = 1;
	payload_fill(play, rtp + RTP_HDR, ts);

	if (write(fd, buf, sizeof(buf)) < 0)
		perror("write");
}

static void packets_read(int fd, FILE *out, unsigned int *rtp, unsigned int *other)
{
	uint8_t buf[sizeof(struct dvf99_voice_pkt) + DVF99_VOICE_PKT_MAX];
	struct dvf99_voice_pkt *pkt = (struct dvf99_voice_pkt *)buf;
	ssize_t len;

	while ((len = read(fd, buf, sizeof(buf))) > (ssize_t)sizeof(*pkt)) {
		if (pkt->type != DVF99_VOICE_PKT_RTP) {
			printf("record type %u, %zd bytes\n", pkt->type, len);
			(*other)++;
			continue;
		}
		(*rtp)++;
		if (out)
			fwrite(pkt->data + RTP_HDR, 1, len - sizeof(*pkt) - RTP_HDR, out);
	}
}

int main(int argc, char **argv)
{
	struct dvf99_voice_config cfg = {
		.codec = DVF99_VOICE_CODEC_PCMU,
		.ssrc = 0x55aa1234,
		.ptime_ms = PTIME_MS,
		.tx_pt = PT_PCMU,
		.rx_pt = PT_PCMU,
		.tx_pt_event = PT_EVENT,
		.rx_pt_event = PT_EVENT,
		.direction = DVF99_VOICE_DIR_SENDRECV,
	};
	unsigned int seconds = argc > 1 ? atoi(argv[1]) : 10;
	unsigned int index = 0, rtp = 0, other = 0;
	FILE *out = argc > 2 ? fopen(argv[2], "wb") : NULL;
	FILE *play = argc > 3 ? fopen(argv[3], "rb") : NULL;
	struct dvf99_voice_stats stats;
	uint64_t start, next;
	int fd;

	fd = open(DEV_PATH, O_RDWR | O_NONBLOCK);
	if (fd < 0) {
		perror(DEV_PATH);
		return 1;
	}
	if (ioctl(fd, DVF99_VOICE_START, &cfg)) {
		perror("start");
		return 1;
	}

	start = now_ms();
	next = start;
	while (now_ms() - start < seconds * MS_PER_S) {
		struct pollfd pfd = { .fd = fd, .events = POLLIN };
		uint64_t now = now_ms();

		if (now >= next) {
			packet_write(fd, play, index++);
			next += PTIME_MS;
		}
		poll(&pfd, 1, next > now ? next - now : 0);
		packets_read(fd, out, &rtp, &other);
	}

	if (ioctl(fd, DVF99_VOICE_STATS, &stats))
		perror("stats");
	else
		printf("stats: sent %u, received %u, lost %u, dropped %u, jitter %u\n",
		       stats.pkts_sent, stats.pkts_recvd, stats.pkts_lost,
		       stats.pkts_dropped, stats.jitter);
	printf("wrote %u packets, read %u RTP packets and %u other records\n",
	       index, rtp, other);

	if (ioctl(fd, DVF99_VOICE_STOP))
		perror("stop");
	close(fd);
	if (out)
		fclose(out);

	return 0;
}
