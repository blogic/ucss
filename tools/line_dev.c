// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <linux/dvf99_voice.h>

#define LINE_DEVICE		"/dev/css-voice"
#define LINE_MS_PER_S		1000
#define LINE_TONE_ARGS		9

static const char line_digits[] = "0123456789*#ABCD";

static int line_usage(void)
{
	fprintf(stderr,
		"usage: line_dev tone <now|offhook> <hz1> <hz2> <level> <on_ms> <off_ms> <digit stop 0|1>\n"
		"       line_dev digits <seconds>\n");

	return EXIT_FAILURE;
}

static int line_tone(int fd, char **argv)
{
	struct dvf99_voice_tone tone = {
		.when = strcmp(argv[2], "offhook") ? DVF99_VOICE_TONE_NOW :
						    DVF99_VOICE_TONE_OFF_HOOK,
		.stop_on_digit = atoi(argv[8]),
		.count = atoi(argv[6]) ? 1 : 0,
		.loop = 1,
		.level = atoi(argv[5]),
		.seg = {
			{ { atoi(argv[3]), atoi(argv[4]) }, atoi(argv[6]) },
			{ { 0, 0 }, atoi(argv[7]) },
		},
	};

	if (tone.count && tone.seg[1].ms)
		tone.count = 2;

	if (ioctl(fd, DVF99_VOICE_TONE, &tone)) {
		perror("DVF99_VOICE_TONE");
		return EXIT_FAILURE;
	}

	return EXIT_SUCCESS;
}

static void line_record_print(const unsigned char *buf, ssize_t len)
{
	const struct dvf99_voice_pkt *pkt = (const void *)buf;
	const struct dvf99_voice_dtmf_rx *dtmf = (const void *)pkt->data;

	if (len < (ssize_t)(sizeof(*pkt) + sizeof(*dtmf)) ||
	    pkt->type != DVF99_VOICE_PKT_LINE_DTMF) {
		printf("record type %u, %zd bytes\n", pkt->type, len);
		return;
	}

	printf("%u ms: digit %c %s", pkt->time_ms,
	       dtmf->event < sizeof(line_digits) - 1 ? line_digits[dtmf->event] : '?',
	       dtmf->end ? "end" : "start");
	if (dtmf->end)
		printf(", %u ms", dtmf->duration);
	printf("\n");
	fflush(stdout);
}

static int line_digits_read(int fd, int seconds)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	unsigned char buf[sizeof(struct dvf99_voice_pkt) + DVF99_VOICE_PKT_MAX];
	time_t end = time(NULL) + seconds;
	ssize_t len;

	while (time(NULL) < end) {
		if (poll(&pfd, 1, LINE_MS_PER_S) <= 0)
			continue;
		if (pfd.revents & (POLLERR | POLLHUP))
			return EXIT_FAILURE;
		len = read(fd, buf, sizeof(buf));
		if (len > 0)
			line_record_print(buf, len);
	}

	return EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
	int fd, ret;

	if (argc < 3)
		return line_usage();

	fd = open(LINE_DEVICE, O_RDWR | O_NONBLOCK);
	if (fd < 0) {
		perror(LINE_DEVICE);
		return EXIT_FAILURE;
	}

	if (!strcmp(argv[1], "tone") && argc == LINE_TONE_ARGS)
		ret = line_tone(fd, argv);
	else if (!strcmp(argv[1], "digits"))
		ret = line_digits_read(fd, atoi(argv[2]));
	else
		ret = line_usage();

	close(fd);

	return ret;
}
