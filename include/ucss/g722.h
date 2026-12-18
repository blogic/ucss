/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 Adtran Inc. */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_G722_H
#define UCSS_G722_H

#include <ucss/types.h>

#define G722_QMF_TAPS		24
#define G722_POLES		3
#define G722_ZEROS		7

struct g722_band {
	s32 s;
	s32 sz;
	s32 r[G722_POLES];
	s32 a[G722_POLES];
	s32 p[G722_POLES];
	s32 d[G722_ZEROS];
	s32 b[G722_ZEROS];
	s32 nb;
	s32 det;
};

struct g722_adpcm {
	struct g722_band band[2];
	s16 qmf[G722_QMF_TAPS];
};

struct g722 {
	struct g722_adpcm encoder;
	struct g722_adpcm decoder;
};

void g722_init(struct g722 *g);
void g722_encode(struct g722 *g, const s16 *pcm, unsigned int bytes, u8 *out);
void g722_decode(struct g722 *g, const u8 *in, unsigned int bytes, s16 *pcm);

#endif
