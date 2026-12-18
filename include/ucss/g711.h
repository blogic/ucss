/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_G711_H
#define UCSS_G711_H

#include <ucss/types.h>

s16 g711_ulaw_decode(u8 code);
u8 g711_ulaw_encode(s16 sample);
s16 g711_alaw_decode(u8 code);
u8 g711_alaw_encode(s16 sample);

#endif
