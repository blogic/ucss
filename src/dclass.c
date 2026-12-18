// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/cpu.h>
#include <ucss/dclass.h>
#include <ucss/io.h>
#include <ucss/log.h>
#include <ucss/rate.h>

#define DCLASS_BASE		0x09100000
#define DCLASS_CNTRL		(DCLASS_BASE + 0x00)
#define DCLASS_STAT		(DCLASS_BASE + 0x04)
#define DCLASS_MODE		(DCLASS_BASE + 0x08)
#define DCLASS_FIFO		(DCLASS_BASE + 0x0c)
#define DCLASS_BQ		(DCLASS_BASE + 0x10)

#define DCLASS_CNTRL_START	BIT(0)
#define DCLASS_CNTRL_REV2	(1u << 22)
#define DCLASS_CNTRL_MODE2	0x001b0800
#define DCLASS_CNTRL_MODE2_FB	0x00108900
#define DCLASS_MODE_VALUE	0x00007930
#define DCLASS_STAT_COUNT(v)	(((v) >> 4) & 0x1f)
#define DCLASS_FIFO_DEPTH	16
#define DCLASS_FEED_SHIFT	3

#define SYSCFG_CHIP_REV		0x05200020
#define DCLASS_CHIP_REV_MIN	2

static const u32 dclass_mode2_bq[] = {
	0x00000c80, 0x00001900, 0x00000c80, 0x0001b8f8, 0xffff40c8,
	0x000003d2, 0x000007a3, 0x000003d2, 0x0001b89c, 0xffff3779,
	0x00000a16, 0x0000142c, 0x00000a16, 0x0001c889, 0xffff0dda,
	0x0000081f, 0x0000103f, 0x0000081f, 0x0001bbe3, 0xffff25ed,
};

static bool dclass_on;
static volatile u32 dclass_fills;

/**
 * dclass_open() - configure the D-class modulator for 32000 samples per second
 * @rate_hz: clock rate of the block that the host set
 *
 * Takes the first set of mode 2 for 27648000 Hz and the fallback set for
 * 19010416 Hz. Must run before the frame interrupt feeds the FIFO.
 *
 * Return: 0 on success, -1 for an old chip revision or a clock rate of
 * neither set.
 */
int dclass_open(u32 rate_hz)
{
	s32 rev = (s32)readl(SYSCFG_CHIP_REV);
	u32 cntrl, flags;
	unsigned int i;

	if (rev < DCLASS_CHIP_REV_MIN) {
		log_printf("dclass: chip revision %d, no working sequence\n", rev);
		return -1;
	}

	if (rate_hz == DCLASS_RATE_FIRST)
		cntrl = DCLASS_CNTRL_MODE2;
	else if (rate_hz == DCLASS_RATE_FALLBACK)
		cntrl = DCLASS_CNTRL_MODE2_FB;
	else {
		log_printf("dclass: clock %u Hz fits no set of mode 2\n", rate_hz);
		return -1;
	}

	flags = cpu_irq_save();
	for (i = 0; i < ARRAY_SIZE(dclass_mode2_bq); i++)
		writel(dclass_mode2_bq[i], DCLASS_BQ + i * 4);
	writel(DCLASS_MODE_VALUE, DCLASS_MODE);
	writel((cntrl & ~DCLASS_CNTRL_START) | DCLASS_CNTRL_REV2, DCLASS_CNTRL);
	writel(readl(DCLASS_CNTRL) | DCLASS_CNTRL_START, DCLASS_CNTRL);
	dclass_on = true;
	cpu_irq_restore(flags);

	log_printf("dclass: mode 2 at %u Hz, chip revision %d, stat %08x\n",
		   rate_hz, rev, readl(DCLASS_STAT));

	return 0;
}

/**
 * dclass_feed() - write the samples of one tick to the D-class FIFO
 * @samples: RATE_TICK_SAMPLES samples at 32000 Hz, oldest first
 *
 * Runs in the frame interrupt. Scales the samples down for the gain of
 * the biquads and tops the FIFO up with the last sample when it runs low.
 */
void dclass_feed(const s16 *samples)
{
	unsigned int i, n, free;
	s32 last = 0;

	if (!dclass_on)
		return;

	free = DCLASS_STAT_COUNT(readl(DCLASS_STAT));
	n = free < RATE_TICK_SAMPLES ? free : RATE_TICK_SAMPLES;
	for (i = 0; i < n; i++) {
		last = samples[i] >> DCLASS_FEED_SHIFT;
		writel((u32)last, DCLASS_FIFO);
	}

	free = DCLASS_STAT_COUNT(readl(DCLASS_STAT));
	while (free >= DCLASS_FIFO_DEPTH - RATE_TICK_SAMPLES) {
		writel((u32)last, DCLASS_FIFO);
		dclass_fills++;
		free--;
	}
}

/**
 * dclass_fill_count() - number of fill samples that the feed added
 *
 * Return: the count since the open.
 */
u32 dclass_fill_count(void)
{
	return dclass_fills;
}
