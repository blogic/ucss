/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_VOICE_H
#define UCSS_VOICE_H

#include <ucss/types.h>

#define UCSS_VOICE_NAME		"ucss-voice"
#define UCSS_VOICE_REPLY	0x80
#define UCSS_VOICE_STREAMS	2
#define UCSS_VOICE_RATE		16000
#define UCSS_VOICE_TICK_SAMPLES	2
#define UCSS_VOICE_VOLUME_MAX	8

enum ucss_voice_type {
	UCSS_VOICE_START = 1,
	UCSS_VOICE_UPDATE = 2,
	UCSS_VOICE_STOP = 3,
	UCSS_VOICE_DTMF = 4,
	UCSS_VOICE_STATS = 5,
	UCSS_VOICE_RTP = 6,
	UCSS_VOICE_EVENT = 7,
	UCSS_VOICE_RTCP = 8,
	UCSS_VOICE_TONE = 9,
	UCSS_VOICE_HOOK = 10,
};

#define UCSS_VOICE_STREAM_LINE	0xff
#define UCSS_VOICE_PT_NONE	0xff
#define UCSS_VOICE_TONE_FREQS	2
#define UCSS_VOICE_TONE_SEGS	8
#define UCSS_VOICE_TONE_SLOTS	2

enum ucss_voice_tone_when {
	UCSS_VOICE_TONE_NOW,
	UCSS_VOICE_TONE_OFF_HOOK,
};

enum ucss_voice_codec {
	UCSS_VOICE_CODEC_PCMU,
	UCSS_VOICE_CODEC_PCMA,
	UCSS_VOICE_CODEC_G722,
};

enum ucss_voice_dir {
	UCSS_VOICE_DIR_SENDRECV,
	UCSS_VOICE_DIR_SENDONLY,
	UCSS_VOICE_DIR_RECVONLY,
	UCSS_VOICE_DIR_INACTIVE,
};

enum ucss_voice_event_type {
	UCSS_VOICE_EVENT_FIRST_RX,
	UCSS_VOICE_EVENT_SSRC,
	UCSS_VOICE_EVENT_DTMF,
	UCSS_VOICE_EVENT_LINE_DTMF,
};

#define UCSS_VOICE_CNAME_LEN	32
#define UCSS_VOICE_RTT_NONE	0xffffffffu

struct ucss_voice_hdr {
	u8 type;
	u8 stream;
	u16 seq;
} __attribute__((packed));

struct ucss_voice_config {
	u32 codec;
	u32 ssrc;
	u32 timestamp;
	u16 ptime_ms;
	u8 tx_pt;
	u8 rx_pt;
	u8 tx_pt_event;
	u8 rx_pt_event;
	u8 direction;
	u8 detached;
	u8 rtcp;
	u8 rtcp_interval_s;
	u16 reserved;
	u32 ntp_sec;
	u32 ntp_frac;
	char cname[UCSS_VOICE_CNAME_LEN];
} __attribute__((packed));

struct ucss_voice_dtmf {
	u8 event;
	u8 volume;
	u16 duration_ms;
} __attribute__((packed));

struct ucss_voice_tone_seg {
	u16 freq[UCSS_VOICE_TONE_FREQS];
	u16 ms;
} __attribute__((packed));

struct ucss_voice_tone {
	u8 slot;
	u8 when;
	u8 stop_on_digit;
	u8 count;
	u8 loop;
	u8 loop_from;
	u16 level;
	u32 limit_ms;
	struct ucss_voice_tone_seg seg[UCSS_VOICE_TONE_SEGS];
} __attribute__((packed));

struct ucss_voice_hook {
	u8 off_hook;
} __attribute__((packed));

struct ucss_voice_reply {
	s32 status;
} __attribute__((packed));

struct ucss_voice_stats {
	u32 pkts_sent;
	u32 pkts_recvd;
	u32 bytes_sent;
	u32 bytes_recvd;
	u32 jitter;
	u32 pkts_lost;
	u32 pkts_dropped;
	u32 erasures;
	u32 late;
	u32 duplicates;
	u32 restarts;
	u32 resyncs;
	u32 ear_underruns;
	u32 mic_overruns;
	u32 rtt_ms;
} __attribute__((packed));

struct ucss_voice_event {
	u32 type;
	u32 ssrc;
	u32 timestamp;
	u16 seq;
	u8 pt;
	u8 dtmf_event;
	u8 dtmf_volume;
	u8 dtmf_end;
	u16 dtmf_duration;
} __attribute__((packed));

void voice_init(void);
bool voice_active(void);
int voice_audio_set(u8 mode, u8 volume, bool mute);
bool voice_output_active(void);
void voice_out_pop(s16 *ear, s16 *spk);
void voice_play_push(const s16 *play);
void voice_playback_set(bool on);
void voice_mic_push(const s16 *mic);
bool voice_line_active(void);
void voice_line_push(const s16 *line);

#endif
