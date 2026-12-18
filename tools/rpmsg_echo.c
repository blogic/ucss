// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 John Crispin <john@phrozen.org>
 *
 * Send messages to the rpmsg-raw echo endpoint of the ucss firmware and
 * check each reply. Usage: rpmsg_echo <device> [count] [size]
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ECHO_SIZE_MAX	496

static long long now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

int main(int argc, char **argv)
{
	unsigned char tx[ECHO_SIZE_MAX], rx[ECHO_SIZE_MAX];
	long long start, rtt, rtt_max = 0, rtt_sum = 0;
	int count = argc > 2 ? atoi(argv[2]) : 100;
	int size = argc > 3 ? atoi(argv[3]) : 64;
	int fd, i, j, bad = 0;
	ssize_t len;

	if (argc < 2 || size < 1 || size > ECHO_SIZE_MAX || count < 1) {
		fprintf(stderr, "usage: %s <device> [count] [size <= %d]\n",
			argv[0], ECHO_SIZE_MAX);
		return 1;
	}

	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "open %s: %s\n", argv[1], strerror(errno));
		return 1;
	}

	for (i = 0; i < count; i++) {
		for (j = 0; j < size; j++)
			tx[j] = (unsigned char)(i + j);

		start = now_us();
		if (write(fd, tx, size) != size) {
			fprintf(stderr, "write %d: %s\n", i, strerror(errno));
			return 1;
		}

		len = read(fd, rx, sizeof(rx));
		rtt = now_us() - start;
		if (len != size || memcmp(tx, rx, size))
			bad++;

		rtt_sum += rtt;
		if (rtt > rtt_max)
			rtt_max = rtt;
	}

	printf("%d messages of %d bytes, %d bad, rtt avg %lld us max %lld us\n",
	       count, size, bad, rtt_sum / count, rtt_max);

	close(fd);

	return bad ? 1 : 0;
}
