/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_FIFO_H
#define UCSS_FIFO_H

#include <ucss/types.h>

#define FIFO_SIZE		512
#define FIFO_MASK		(FIFO_SIZE - 1)

#define fifo_barrier()		asm volatile("" : : : "memory")

struct fifo {
	s16 buf[FIFO_SIZE];
	volatile u32 wr;
	volatile u32 rd;
};

static inline u32 fifo_level(const struct fifo *f)
{
	return f->wr - f->rd;
}

static inline s16 fifo_peek(const struct fifo *f, u32 i)
{
	return f->buf[(f->rd + i) & FIFO_MASK];
}

static inline void fifo_poke(struct fifo *f, u32 i, s16 v)
{
	f->buf[(f->wr + i) & FIFO_MASK] = v;
}

static inline void fifo_commit(struct fifo *f, u32 count)
{
	fifo_barrier();
	f->wr += count;
}

static inline void fifo_drop(struct fifo *f, u32 count)
{
	fifo_barrier();
	f->rd += count;
}

#endif
