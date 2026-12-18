/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_PCM_H
#define UCSS_PCM_H

#include <ucss/types.h>

#define UCSS_PCM_NAME		"ucss-pcm"
#define UCSS_PCM_REPLY		0x80

enum ucss_pcm_stream {
	UCSS_PCM_CODEC1_PLAYBACK,
	UCSS_PCM_CODEC2_PLAYBACK,
	UCSS_PCM_CODEC1_CAPTURE,
	UCSS_PCM_CODEC2_CAPTURE,
	UCSS_PCM_STREAM_NUM,
};

enum ucss_pcm_type {
	UCSS_PCM_OPEN = 1,
	UCSS_PCM_START = 2,
	UCSS_PCM_STOP = 3,
	UCSS_PCM_CLOSE = 4,
	UCSS_PCM_PERIOD = 5,
	UCSS_PCM_AUDIO = 6,
};

enum ucss_pcm_mode {
	UCSS_PCM_MODE_IDLE,
	UCSS_PCM_MODE_HANDSET,
	UCSS_PCM_MODE_HEADSET,
	UCSS_PCM_MODE_SPEAKER,
	UCSS_PCM_MODE_HANDSET_SPEAKER,
	UCSS_PCM_MODE_HEADSET_SPEAKER,
	UCSS_PCM_MODE_LINE,
	UCSS_PCM_MODE_NUM,
};

struct ucss_pcm_hdr {
	u8 type;
	u8 stream;
	u16 seq;
} __attribute__((packed));

struct ucss_pcm_open {
	u32 buf_addr;
	u32 buf_bytes;
	u32 period_bytes;
	u32 rate;
} __attribute__((packed));

struct ucss_pcm_reply {
	s32 status;
} __attribute__((packed));

struct ucss_pcm_audio {
	u8 mode;
	u8 volume;
	u8 mute;
	u8 reserved;
} __attribute__((packed));

struct ucss_pcm_period {
	u32 pos;
	u32 frames;
} __attribute__((packed));

void pcm_init(void);

#endif
