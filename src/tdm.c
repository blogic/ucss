// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/io.h>
#include <ucss/tdm.h>

#define TDM1_BASE		0x05f00000
#define TDM_CFG_1		0x04
#define TDM_INT_ENABLE		0x20
#define TDM_INT_CLEAR		0x28
#define TDM_STATUS		0x30
#define TDM_TX_DATA		0x38
#define TDM_RX_DATA		0x3c

#define TDM_CFG_1_SLOTS		0x1f
#define TDM_INT_CLEAR_ERRORS	0x3
#define TDM_STATUS_TX_AVAIL(s)	((s) & 0x7f)
#define TDM_STATUS_RX_FULL(s)	(((s) >> 8) & 0x7f)

#define TDM_FIFO_SAMPLES	128
#define TDM_SAMPLE_SHIFT	16
#define TDM_LINE_SLOT		0

static unsigned int tdm_slots;
static s16 tdm_in_last;
static struct tdm_stats tdm_stat;

static s16 tdm_frame_read(void)
{
	unsigned int slot;
	s16 sample = 0;
	u32 word;

	for (slot = 0; slot < tdm_slots; slot++) {
		word = readl(TDM1_BASE + TDM_RX_DATA);
		if (slot == TDM_LINE_SLOT)
			sample = (s32)word >> TDM_SAMPLE_SHIFT;
	}

	return sample;
}

static void tdm_frame_write(s16 sample)
{
	unsigned int slot;

	for (slot = 0; slot < tdm_slots; slot++)
		writel(slot == TDM_LINE_SLOT ?
		       (u32)(u16)sample << TDM_SAMPLE_SHIFT : 0,
		       TDM1_BASE + TDM_TX_DATA);
}

/**
 * tdm_open() - take over the FIFOs of TDM block 1
 *
 * The host configures the block, runs its clock and enables it. The frame
 * tick moves the samples, so the block needs no interrupt.
 */
void tdm_open(void)
{
	unsigned int frames;

	tdm_slots = (readl(TDM1_BASE + TDM_CFG_1) & TDM_CFG_1_SLOTS) + 1;
	writel(0, TDM1_BASE + TDM_INT_ENABLE);

	for (frames = TDM_FIFO_SAMPLES / tdm_slots; frames; frames--) {
		if (!TDM_STATUS_RX_FULL(readl(TDM1_BASE + TDM_STATUS)))
			break;
		tdm_frame_read();
	}

	writel(TDM_INT_CLEAR_ERRORS, TDM1_BASE + TDM_INT_CLEAR);
}

/**
 * tdm_exchange() - move the line sample of one frame tick
 * @out: sample to send in the line slot
 *
 * Runs in FIQ mode. Takes all frames that the RX FIFO holds and fills the
 * free space of the TX FIFO with @out.
 *
 * Return: the newest received sample of the line slot.
 */
s16 tdm_exchange(s16 out)
{
	u32 status = readl(TDM1_BASE + TDM_STATUS);
	unsigned int rx = TDM_STATUS_RX_FULL(status);
	unsigned int tx = TDM_STATUS_TX_AVAIL(status);

	if (!rx)
		tdm_stat.rx_empty++;
	else
		tdm_stat.rx_extra += rx - 1;

	for (; rx; rx--)
		tdm_in_last = tdm_frame_read();

	if (tx)
		tdm_stat.tx_extra += tx - 1;

	for (; tx; tx--)
		tdm_frame_write(out);

	return tdm_in_last;
}

/**
 * tdm_stats_get() - copy the slip counters of the transfer
 * @stats: takes the counters
 */
void tdm_stats_get(struct tdm_stats *stats)
{
	*stats = tdm_stat;
}
