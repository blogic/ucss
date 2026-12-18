// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/aec.h>
#include <ucss/be.h>
#include <ucss/cpu.h>
#include <ucss/drc.h>
#include <ucss/dsp.h>
#include <ucss/dtmf.h>
#include <ucss/eq.h>
#include <ucss/event.h>
#include <ucss/fifo.h>
#include <ucss/g711.h>
#include <ucss/g722.h>
#include <ucss/jbuf.h>
#include <ucss/plc.h>
#include <ucss/pcm.h>
#include <ucss/rate.h>
#include <ucss/rpmsg.h>
#include <ucss/rtcp.h>
#include <ucss/string.h>
#include <ucss/time.h>
#include <ucss/tone.h>
#include <ucss/tsm.h>
#include <ucss/voice.h>

#define VOICE_FRAME		160
#define VOICE_FRAME_NB		80
#define VOICE_FRAME_BYTES	80
#define VOICE_FRAME_TS		80
#define VOICE_FRAME_MS		10
#define VOICE_PTIME_MAX_MS	60
#define VOICE_NB_CONV_RATE	16000

#define VOICE_EAR_LOW		80
#define VOICE_EAR_PREFILL	80
#define VOICE_FIFO_LIMIT	480

#define VOICE_RTP_HDR		12
#define VOICE_RTP_VERSION	2
#define VOICE_RTP_VERSION_SHIFT	6
#define VOICE_RTP_PADDING	0x20
#define VOICE_RTP_EXTENSION	0x10
#define VOICE_RTP_CC_MASK	0x0f
#define VOICE_RTP_MARKER	0x80
#define VOICE_RTP_PT_MASK	0x7f
#define VOICE_RTP_EXT_HDR	4
#define VOICE_RTP_WORD		4
#define VOICE_RTP_SEQ_MOD	0x10000
#define VOICE_EVENT_BYTES	4
#define VOICE_EVENT_END		0x80
#define VOICE_EVENT_VOLUME	0x3f
#define VOICE_EVENT_MAX		16
#define VOICE_EVENT_END_PACKETS	3
#define VOICE_EVENT_MS_MAX	8000
#define VOICE_TS_PER_MS		8

#define VOICE_US_PER_TS		125
#define VOICE_JITTER_SHIFT	4
#define VOICE_GAIN_SHIFT	12
#define VOICE_GAIN_UNITY	(1 << VOICE_GAIN_SHIFT)
#define VOICE_SEND_GAIN_EAR	5120

#define VOICE_TONE_HOLD_FRAMES	10

#define VOICE_EINVAL		(-22)
#define VOICE_EBUSY		(-16)

#define VOICE_PKT_OFFSET	sizeof(struct ucss_voice_hdr)
#define VOICE_RTCP_INTERVAL_S	5
#define VOICE_RTCP_LOST_MAX	0x7fffff
#define VOICE_RTCP_FRACTION_SHIFT	8
#define VOICE_NTP_FRAC_SHIFT	32
#define VOICE_NTP_MID_SHIFT	16
#define VOICE_US_PER_S		1000000u
#define VOICE_MS_PER_S		1000
#define VOICE_PAYLOAD_OFFSET	(VOICE_PKT_OFFSET + VOICE_RTP_HDR)

struct voice_dtmf {
	bool active;
	bool started;
	u8 event;
	u8 volume;
	u32 ts;
	u32 total;
	u32 sent;
	unsigned int end_left;
};

struct voice_stream {
	bool running;
	struct ucss_voice_config cfg;
	struct jbuf jb;
	struct tsm tsm;
	struct rate_conv up;
	struct rate_conv down;
	struct g722 g722;
	struct plc plc;
	u8 tx_buf[RPMSG_PAYLOAD_MAX];
	unsigned int tx_fill;
	unsigned int tx_bytes;
	u16 tx_seq;
	u32 tx_ts;
	bool tx_marker;
	struct voice_dtmf dtmf;
	bool rx_seen;
	u32 rx_ssrc;
	u16 rx_seq_base;
	u16 rx_seq_max;
	u32 rx_seq_cycles;
	u32 rx_transit;
	u32 rx_jitter;
	u64 ntp;
	u32 ntp_time_us;
	u32 rtcp_next_us;
	u32 rtcp_pkts_sent;
	u32 rtcp_expected;
	u32 rtcp_received;
	u32 sr_ntp_mid;
	u32 sr_time_us;
	bool sr_seen;
	struct ucss_voice_stats stats;
};

static const u16 voice_volume_gain[UCSS_VOICE_VOLUME_MAX + 1] = {
	516, 728, 1029, 1453, 2053, 2900, VOICE_GAIN_UNITY, 5786, 8173,
};

static struct voice_stream voice_streams[UCSS_VOICE_STREAMS];
struct voice_rx_chain {
	u8 eq;
	u8 drc;
	bool on;
};

struct voice_chain {
	struct voice_rx_chain ear;
	struct voice_rx_chain spk;
	u8 send_eq;
	u8 send_drc;
	u16 send_gain;
};

static const struct voice_chain voice_chains[UCSS_PCM_MODE_NUM] = {
	[UCSS_PCM_MODE_IDLE] = {
		.send_gain = VOICE_GAIN_UNITY,
	},
	[UCSS_PCM_MODE_HANDSET] = {
		.ear = { EQ_EAR_HANDSET, DRC_EAR, true },
		.send_eq = EQ_SEND_HANDSET, .send_gain = VOICE_SEND_GAIN_EAR,
	},
	[UCSS_PCM_MODE_HEADSET] = {
		.ear = { EQ_NONE, DRC_EAR, true },
		.send_gain = VOICE_SEND_GAIN_EAR,
	},
	[UCSS_PCM_MODE_SPEAKER] = {
		.spk = { EQ_SPEAKER_HANDSFREE, DRC_LOUDSPEAKER, true },
		.send_eq = EQ_SEND_HANDSFREE, .send_drc = DRC_SEND_HANDSFREE,
		.send_gain = VOICE_GAIN_UNITY,
	},
	[UCSS_PCM_MODE_HANDSET_SPEAKER] = {
		.ear = { EQ_EAR_HANDSET_SPEAKER, DRC_EAR_SPEAKER, true },
		.spk = { EQ_NONE, DRC_LOUDSPEAKER_HANDSET, true },
		.send_eq = EQ_SEND_HANDSET, .send_gain = VOICE_SEND_GAIN_EAR,
	},
	[UCSS_PCM_MODE_HEADSET_SPEAKER] = {
		.ear = { EQ_NONE, DRC_EAR_SPEAKER, true },
		.spk = { EQ_NONE, DRC_LOUDSPEAKER_HEADSET, true },
		.send_gain = VOICE_SEND_GAIN_EAR,
	},
	[UCSS_PCM_MODE_LINE] = {
		.ear = { EQ_NONE, DRC_NONE, true },
		.send_gain = VOICE_GAIN_UNITY,
	},
};

struct voice_output {
	struct eq eq;
	struct drc drc;
	struct fifo fifo;
	bool on;
};

static struct voice_output voice_ear;
static struct voice_output voice_spk;
static struct eq voice_send_eq;
static struct drc voice_send_drc;
static u32 voice_send_gain = VOICE_GAIN_UNITY;
static u8 voice_mode;
static struct fifo voice_play;
static struct fifo voice_mic;
static volatile bool voice_on;
static volatile bool voice_play_on;
static volatile bool voice_out_on;
static u32 voice_host_addr;
static u32 voice_receive_gain = VOICE_GAIN_UNITY;
static bool voice_mic_mute;
static u32 voice_ear_underruns;
static u32 voice_mic_overruns;
static struct tone voice_tones[UCSS_VOICE_TONE_SLOTS];
static bool voice_tone_digit_stop[UCSS_VOICE_TONE_SLOTS];
static unsigned int voice_tone_hold;
static struct ucss_voice_tone voice_hook_tone;
static bool voice_line_digit;
static struct dtmf voice_dtmf;
static struct fifo voice_line;
static volatile bool voice_line_on;

static void voice_output_update(void);
static void voice_rx(struct rpmsg_ept *ept, u32 src, const void *data, u32 len);
static void voice_band_apply(void);

static struct rpmsg_ept voice_ept = {
	.name = UCSS_VOICE_NAME,
	.cb = voice_rx,
};

static bool stream_receives(const struct voice_stream *s)
{
	return s->running && (s->cfg.direction == UCSS_VOICE_DIR_SENDRECV ||
			      s->cfg.direction == UCSS_VOICE_DIR_RECVONLY);
}

static bool stream_sends(const struct voice_stream *s)
{
	return s->running && (s->cfg.direction == UCSS_VOICE_DIR_SENDRECV ||
			      s->cfg.direction == UCSS_VOICE_DIR_SENDONLY);
}

/**
 * voice_active() - tell whether a voice stream runs
 *
 * Return: true while at least one stream runs.
 */
bool voice_active(void)
{
	return voice_on;
}

/**
 * voice_output_active() - tell whether the receive chains run
 *
 * Return: true while a voice stream or the playback input runs.
 */
bool voice_output_active(void)
{
	return voice_out_on;
}

/**
 * voice_out_pop() - take the output of both receive chains for one frame tick
 * @ear: takes UCSS_VOICE_TICK_SAMPLES samples of the ear chain
 * @spk: takes UCSS_VOICE_TICK_SAMPLES samples of the loudspeaker chain
 *
 * Runs in FIQ mode. Gives silence while the chains do not run or their FIFOs
 * are empty.
 */
void voice_out_pop(s16 *ear, s16 *spk)
{
	unsigned int i;

	if (!voice_out_on ||
	    fifo_level(&voice_ear.fifo) < UCSS_VOICE_TICK_SAMPLES) {
		memset(ear, 0, UCSS_VOICE_TICK_SAMPLES * sizeof(*ear));
		memset(spk, 0, UCSS_VOICE_TICK_SAMPLES * sizeof(*spk));
		voice_ear_underruns += voice_out_on;
		return;
	}

	for (i = 0; i < UCSS_VOICE_TICK_SAMPLES; i++) {
		ear[i] = fifo_peek(&voice_ear.fifo, i);
		spk[i] = fifo_peek(&voice_spk.fifo, i);
	}
	fifo_drop(&voice_ear.fifo, UCSS_VOICE_TICK_SAMPLES);
	fifo_drop(&voice_spk.fifo, UCSS_VOICE_TICK_SAMPLES);

	if (fifo_level(&voice_ear.fifo) <= VOICE_EAR_LOW)
		event_post(EVENT_VOICE);
}

/**
 * voice_play_push() - hand the playback input of one frame tick to the mixer
 * @play: UCSS_VOICE_TICK_SAMPLES samples at UCSS_VOICE_RATE
 *
 * Runs in FIQ mode. The playback input carries the tones of the host; the
 * engine adds it to the decoded voice in front of both receive chains.
 */
void voice_play_push(const s16 *play)
{
	unsigned int i;

	if (!voice_play_on ||
	    fifo_level(&voice_play) + UCSS_VOICE_TICK_SAMPLES > VOICE_FIFO_LIMIT)
		return;

	for (i = 0; i < UCSS_VOICE_TICK_SAMPLES; i++)
		fifo_poke(&voice_play, i, play[i]);
	fifo_commit(&voice_play, UCSS_VOICE_TICK_SAMPLES);
}

/**
 * voice_mic_push() - hand the send samples of one frame tick to the encoder
 * @mic: UCSS_VOICE_TICK_SAMPLES samples at UCSS_VOICE_RATE
 *
 * Runs in FIQ mode.
 */
void voice_mic_push(const s16 *mic)
{
	unsigned int i;

	if (!voice_on)
		return;
	if (fifo_level(&voice_mic) + UCSS_VOICE_TICK_SAMPLES > VOICE_FIFO_LIMIT) {
		voice_mic_overruns++;
		return;
	}

	for (i = 0; i < UCSS_VOICE_TICK_SAMPLES; i++)
		fifo_poke(&voice_mic, i, mic[i]);
	fifo_commit(&voice_mic, UCSS_VOICE_TICK_SAMPLES);

	if (fifo_level(&voice_mic) >= VOICE_FRAME)
		event_post(EVENT_VOICE);
}

/**
 * voice_line_active() - tell whether the telephone line is off hook
 *
 * Return: true from the off-hook message of the host to its on-hook message.
 */
bool voice_line_active(void)
{
	return voice_line_on;
}

/**
 * voice_line_push() - hand the line signal of one frame tick to the detector
 * @line: UCSS_VOICE_TICK_SAMPLES samples at UCSS_VOICE_RATE, behind the
 *	  echo canceller
 *
 * Runs in FIQ mode.
 */
void voice_line_push(const s16 *line)
{
	unsigned int i;

	if (!voice_line_on ||
	    fifo_level(&voice_line) + UCSS_VOICE_TICK_SAMPLES > VOICE_FIFO_LIMIT)
		return;

	for (i = 0; i < UCSS_VOICE_TICK_SAMPLES; i++)
		fifo_poke(&voice_line, i, line[i]);
	fifo_commit(&voice_line, UCSS_VOICE_TICK_SAMPLES);

	if (fifo_level(&voice_line) >= VOICE_FRAME)
		event_post(EVENT_VOICE);
}

static void voice_send(u8 type, u8 stream, u16 seq, const void *body, u32 len)
{
	u8 buf[RPMSG_PAYLOAD_MAX];
	struct ucss_voice_hdr hdr = { .type = type, .stream = stream, .seq = seq };

	memcpy(buf, &hdr, sizeof(hdr));
	memcpy(buf + sizeof(hdr), body, len);
	rpmsg_send(&voice_ept, voice_host_addr, buf, sizeof(hdr) + len);
}

static void frame_output(struct voice_stream *s, const s16 *decoded, s16 *frame)
{
	bool wideband = s->cfg.codec == UCSS_VOICE_CODEC_G722;
	s16 nb[VOICE_FRAME_NB];
	s16 *out = wideband ? frame : nb;

	if (decoded)
		plc_good(&s->plc, decoded, out);
	else
		plc_lost(&s->plc, out);

	if (!wideband)
		rate_interpolate(&s->up, nb, VOICE_FRAME_NB, frame);
}

static void frame_decode(struct voice_stream *s, const struct jbuf_pkt *pkt,
			 s16 *frame)
{
	s16 decoded[VOICE_FRAME];
	unsigned int i;

	if (s->cfg.codec == UCSS_VOICE_CODEC_G722)
		g722_decode(&s->g722, pkt->data, VOICE_FRAME_BYTES, decoded);

	for (i = 0; i < VOICE_FRAME_NB && s->cfg.codec != UCSS_VOICE_CODEC_G722; i++)
		decoded[i] = s->cfg.codec == UCSS_VOICE_CODEC_PCMA ?
			     g711_alaw_decode(pkt->data[i]) :
			     g711_ulaw_decode(pkt->data[i]);

	frame_output(s, decoded, frame);
}

static const s16 voice_silence[VOICE_FRAME];

static void stream_decode(struct voice_stream *s, s16 *frame)
{
	struct jbuf_request req;
	struct jbuf_pkt pkt;

	switch (jbuf_pull(&s->jb, &pkt, &req)) {
	case JBUF_SPEECH:
		frame_decode(s, &pkt, frame);
		break;
	case JBUF_COMFORT_NOISE:
		frame_output(s, voice_silence, frame);
		break;
	case JBUF_ERASURE:
		frame_output(s, s->jb.started && !s->jb.silence ? NULL : voice_silence,
			     frame);
		break;
	}

	if (req.valid)
		tsm_request(&s->tsm, req.insert, req.gap);
}

static void stream_rx_frame(struct voice_stream *s, s16 *frame)
{
	s16 decoded[VOICE_FRAME];

	while (!tsm_block(&s->tsm, frame)) {
		stream_decode(s, decoded);
		tsm_feed(&s->tsm, decoded);
	}
}

static void output_run(struct voice_output *out, const s16 *mix)
{
	s16 frame[VOICE_FRAME] = { 0 };
	unsigned int i;

	if (out->on) {
		memcpy(frame, mix, sizeof(frame));
		eq_run(&out->eq, frame, VOICE_FRAME);
		drc_run(&out->drc, frame, VOICE_FRAME);
	}

	for (i = 0; i < VOICE_FRAME; i++)
		fifo_poke(&out->fifo, i,
			  dsp_clamp((frame[i] * (s32)voice_receive_gain) >> VOICE_GAIN_SHIFT,
				    INT16_MIN, INT16_MAX));
	fifo_commit(&out->fifo, VOICE_FRAME);
}

static bool voice_tones_active(void)
{
	unsigned int n;

	for (n = 0; n < UCSS_VOICE_TONE_SLOTS; n++)
		if (tone_active(&voice_tones[n]))
			return true;

	return false;
}

static bool voice_tone_recent(void)
{
	if (voice_tones_active())
		voice_tone_hold = VOICE_TONE_HOLD_FRAMES;
	else if (voice_tone_hold)
		voice_tone_hold--;

	return voice_tone_hold;
}

static void voice_out_frame(void)
{
	s32 mix[VOICE_FRAME] = { 0 };
	s16 frame[VOICE_FRAME];
	unsigned int n, i;

	for (n = 0; n < UCSS_VOICE_STREAMS; n++) {
		if (!stream_receives(&voice_streams[n]))
			continue;
		stream_rx_frame(&voice_streams[n], frame);
		if (voice_streams[n].cfg.detached)
			continue;
		for (i = 0; i < VOICE_FRAME; i++)
			mix[i] += frame[i];
	}

	if (fifo_level(&voice_play) >= VOICE_FRAME) {
		for (i = 0; i < VOICE_FRAME; i++)
			mix[i] += fifo_peek(&voice_play, i);
		fifo_drop(&voice_play, VOICE_FRAME);
	}
	for (n = 0; n < UCSS_VOICE_TONE_SLOTS; n++)
		tone_mix(&voice_tones[n], mix, VOICE_FRAME);
	aec_adapt_set(!voice_tone_recent());

	for (i = 0; i < VOICE_FRAME; i++)
		frame[i] = dsp_clamp(mix[i], INT16_MIN, INT16_MAX);
	output_run(&voice_ear, frame);
	output_run(&voice_spk, frame);
}

static void stream_rtp_send(struct voice_stream *s, u8 pt, bool marker, u32 ts,
			    u32 payload_len)
{
	u8 *rtp = s->tx_buf + VOICE_PKT_OFFSET;
	struct ucss_voice_hdr hdr = {
		.type = UCSS_VOICE_RTP,
		.stream = s - voice_streams,
	};

	memcpy(s->tx_buf, &hdr, sizeof(hdr));
	rtp[0] = VOICE_RTP_VERSION << VOICE_RTP_VERSION_SHIFT;
	rtp[1] = pt | (marker ? VOICE_RTP_MARKER : 0);
	be16_put(rtp + 2, s->tx_seq++);
	be32_put(rtp + 4, ts);
	be32_put(rtp + 8, s->cfg.ssrc);
	rpmsg_send(&voice_ept, voice_host_addr, s->tx_buf,
		   VOICE_PAYLOAD_OFFSET + payload_len);
	s->stats.pkts_sent++;
}

static void stream_dtmf_packet(struct voice_stream *s, u32 interval_ts)
{
	u8 *payload = s->tx_buf + VOICE_PAYLOAD_OFFSET;
	struct voice_dtmf *d = &s->dtmf;
	bool first = !d->started, end;

	if (first) {
		d->ts = s->tx_ts;
		d->started = true;
	}
	end = d->sent >= d->total;
	if (!end)
		d->sent = d->sent + interval_ts < d->total ?
			  d->sent + interval_ts : d->total;

	payload[0] = d->event;
	payload[1] = d->volume | (end ? VOICE_EVENT_END : 0);
	be16_put(payload + 2, d->sent);
	stream_rtp_send(s, s->cfg.tx_pt_event, first, d->ts, VOICE_EVENT_BYTES);

	if (end && !--d->end_left)
		d->active = false;
}

static void stream_tx_packet(struct voice_stream *s)
{
	u32 interval_ts = s->tx_fill / VOICE_FRAME_BYTES * VOICE_FRAME_TS;

	if (s->dtmf.active) {
		stream_dtmf_packet(s, interval_ts);
	} else {
		stream_rtp_send(s, s->cfg.tx_pt, s->tx_marker, s->tx_ts, s->tx_fill);
		s->stats.bytes_sent += s->tx_fill;
		s->tx_marker = false;
	}

	s->tx_ts += interval_ts;
	s->tx_fill = 0;
}

static void frame_encode(struct voice_stream *s, const s16 *frame, u8 *payload)
{
	s16 nb[VOICE_FRAME_NB];
	unsigned int i;

	if (s->cfg.codec == UCSS_VOICE_CODEC_G722) {
		g722_encode(&s->g722, frame, VOICE_FRAME_BYTES, payload);
		return;
	}

	rate_decimate(&s->down, frame, VOICE_FRAME, nb);
	for (i = 0; i < VOICE_FRAME_NB; i++)
		payload[i] = s->cfg.codec == UCSS_VOICE_CODEC_PCMA ?
			     g711_alaw_encode(nb[i]) : g711_ulaw_encode(nb[i]);
}

static void stream_tx_frame(struct voice_stream *s, const s16 *frame)
{
	frame_encode(s, frame, s->tx_buf + VOICE_PAYLOAD_OFFSET + s->tx_fill);
	s->tx_fill += VOICE_FRAME_BYTES;
	if (s->tx_fill >= s->tx_bytes)
		stream_tx_packet(s);
}

static void stream_tx_idle(struct voice_stream *s)
{
	s->tx_ts += VOICE_FRAME_TS;
	s->tx_fill = 0;
	s->tx_marker = true;
}

static u64 stream_ntp_now(struct voice_stream *s)
{
	u32 elapsed = time_us() - s->ntp_time_us;

	s->ntp += ((u64)elapsed << VOICE_NTP_FRAC_SHIFT) / VOICE_US_PER_S;
	s->ntp_time_us += elapsed;

	return s->ntp;
}

static void stream_report_fill(struct voice_stream *s, struct rtcp_report *r)
{
	u32 expected = s->rx_seq_cycles + s->rx_seq_max - s->rx_seq_base + 1;
	u32 received = s->stats.pkts_recvd;
	u32 interval = expected - s->rtcp_expected;
	s32 lost = expected - received;
	s32 lost_interval = interval - (received - s->rtcp_received);

	s->rtcp_expected = expected;
	s->rtcp_received = received;

	r->ssrc = s->rx_ssrc;
	r->lost = dsp_clamp(lost, 0, VOICE_RTCP_LOST_MAX);
	r->fraction = interval && lost_interval > 0 ?
		      ((u32)lost_interval << VOICE_RTCP_FRACTION_SHIFT) / interval : 0;
	r->seq_ext = s->rx_seq_cycles + s->rx_seq_max;
	r->jitter = s->rx_jitter >> VOICE_JITTER_SHIFT;
	if (!s->sr_seen)
		return;

	r->lsr = s->sr_ntp_mid;
	r->dlsr = ((u64)(time_us() - s->sr_time_us) << VOICE_NTP_MID_SHIFT) /
		  VOICE_US_PER_S;
}

static void stream_rtcp_send(struct voice_stream *s, bool bye)
{
	u64 ntp = stream_ntp_now(s);
	struct rtcp_packet p = {
		.ssrc = s->cfg.ssrc,
		.ntp_sec = ntp >> VOICE_NTP_FRAC_SHIFT,
		.ntp_frac = ntp,
		.rtp_ts = s->tx_ts,
		.pkts = s->stats.pkts_sent,
		.bytes = s->stats.bytes_sent,
		.cname = s->cfg.cname,
		.sender = s->stats.pkts_sent != s->rtcp_pkts_sent,
		.has_report = s->rx_seen,
		.bye = bye,
	};
	u8 buf[RTCP_PACKET_MAX];

	if (s->rx_seen)
		stream_report_fill(s, &p.report);
	s->rtcp_pkts_sent = s->stats.pkts_sent;

	voice_send(UCSS_VOICE_RTCP, s - voice_streams, 0, buf, rtcp_build(buf, &p));
}

static u32 stream_rtcp_interval_us(const struct voice_stream *s)
{
	return (s->cfg.rtcp_interval_s ? s->cfg.rtcp_interval_s :
					 VOICE_RTCP_INTERVAL_S) * VOICE_US_PER_S;
}

static void stream_rtcp_tick(struct voice_stream *s)
{
	if (!s->running || !s->cfg.rtcp ||
	    (s32)(time_us() - s->rtcp_next_us) < 0)
		return;

	s->rtcp_next_us += stream_rtcp_interval_us(s);
	stream_rtcp_send(s, false);
}

static void stream_rtcp_rx(struct voice_stream *s, const u8 *rtcp, u32 len)
{
	struct rtcp_info info;
	u32 delay;

	if (!s->running || !s->cfg.rtcp ||
	    !rtcp_parse(rtcp, len, s->cfg.ssrc, &info)) {
		s->stats.pkts_dropped++;
		return;
	}

	if (info.sr) {
		s->sr_ntp_mid = info.sr_ntp_mid;
		s->sr_time_us = time_us();
		s->sr_seen = true;
	}
	if (!info.report || !info.lsr)
		return;

	delay = (u32)(stream_ntp_now(s) >> VOICE_NTP_MID_SHIFT) - info.lsr - info.dlsr;
	if ((s32)delay < 0)
		delay = 0;
	s->stats.rtt_ms = ((u64)delay * VOICE_MS_PER_S) >> VOICE_NTP_MID_SHIFT;
}

static bool stream_tx_silent(const struct voice_stream *s)
{
	return s->cfg.detached ||
	       (voice_line_digit && s->cfg.tx_pt_event != UCSS_VOICE_PT_NONE);
}

static void voice_mic_frame(void)
{
	static const s16 silence[VOICE_FRAME];
	s16 frame[VOICE_FRAME];
	struct voice_stream *s;
	unsigned int n, i;

	for (i = 0; i < VOICE_FRAME; i++)
		frame[i] = fifo_peek(&voice_mic, i);
	fifo_drop(&voice_mic, VOICE_FRAME);
	eq_run(&voice_send_eq, frame, VOICE_FRAME);
	drc_run(&voice_send_drc, frame, VOICE_FRAME);
	for (i = 0; i < VOICE_FRAME; i++)
		frame[i] = dsp_clamp((frame[i] * (s32)voice_send_gain) >> VOICE_GAIN_SHIFT,
				     INT16_MIN, INT16_MAX);
	if (voice_mic_mute)
		memset(frame, 0, sizeof(frame));

	for (n = 0; n < UCSS_VOICE_STREAMS; n++) {
		s = &voice_streams[n];
		if (stream_sends(s))
			stream_tx_frame(s, stream_tx_silent(s) ? silence : frame);
		else if (s->running)
			stream_tx_idle(s);
		stream_rtcp_tick(s);
	}
}

static void line_dtmf_send(const struct dtmf_result *result)
{
	struct ucss_voice_event ev = {
		.type = UCSS_VOICE_EVENT_LINE_DTMF,
		.dtmf_event = result->event,
		.dtmf_end = result->change == DTMF_CHANGE_END,
		.dtmf_duration = result->duration_ms,
	};

	voice_send(UCSS_VOICE_EVENT, UCSS_VOICE_STREAM_LINE, 0, &ev, sizeof(ev));
}

static void voice_tones_digit_stop(void)
{
	unsigned int n;

	for (n = 0; n < UCSS_VOICE_TONE_SLOTS; n++)
		if (voice_tone_digit_stop[n])
			tone_stop(&voice_tones[n]);
}

static void voice_line_frame(void)
{
	struct dtmf_result result;
	s16 frame[VOICE_FRAME];
	unsigned int i, pos = 0;

	for (i = 0; i < VOICE_FRAME; i++)
		frame[i] = fifo_peek(&voice_line, i);
	fifo_drop(&voice_line, VOICE_FRAME);

	while (pos < VOICE_FRAME) {
		pos += dtmf_run(&voice_dtmf, frame + pos, VOICE_FRAME - pos, &result);
		if (result.change == DTMF_CHANGE_NONE)
			continue;
		voice_line_digit = result.change == DTMF_CHANGE_START;
		if (voice_line_digit)
			voice_tones_digit_stop();
		line_dtmf_send(&result);
	}
}

static void voice_event(void *arg)
{
	(void)arg;

	while (voice_on && fifo_level(&voice_mic) >= VOICE_FRAME)
		voice_mic_frame();
	while (voice_line_on && fifo_level(&voice_line) >= VOICE_FRAME)
		voice_line_frame();
	while (voice_out_on && fifo_level(&voice_ear.fifo) <= VOICE_EAR_LOW)
		voice_out_frame();
	voice_output_update();
}

static void stream_event_send(struct voice_stream *s, u32 type, const u8 *rtp)
{
	struct ucss_voice_event ev = {
		.type = type,
		.ssrc = be32_get(rtp + 8),
		.timestamp = be32_get(rtp + 4),
		.seq = be16_get(rtp + 2),
		.pt = rtp[1] & VOICE_RTP_PT_MASK,
	};

	voice_send(UCSS_VOICE_EVENT, s - voice_streams, 0, &ev, sizeof(ev));
}

static void stream_dtmf_rx(struct voice_stream *s, const u8 *rtp,
			   const u8 *payload, u32 len)
{
	struct ucss_voice_event ev = {
		.type = UCSS_VOICE_EVENT_DTMF,
		.ssrc = be32_get(rtp + 8),
		.timestamp = be32_get(rtp + 4),
		.seq = be16_get(rtp + 2),
		.pt = rtp[1] & VOICE_RTP_PT_MASK,
	};
	u32 off;

	for (off = 0; off + VOICE_EVENT_BYTES <= len; off += VOICE_EVENT_BYTES) {
		ev.dtmf_event = payload[off];
		ev.dtmf_volume = payload[off + 1] & VOICE_EVENT_VOLUME;
		ev.dtmf_end = !!(payload[off + 1] & VOICE_EVENT_END);
		ev.dtmf_duration = be16_get(payload + off + 2);
		voice_send(UCSS_VOICE_EVENT, s - voice_streams, 0, &ev, sizeof(ev));
	}
}

static void stream_rx_track(struct voice_stream *s, const u8 *rtp)
{
	u32 ssrc = be32_get(rtp + 8), transit;
	u16 seq = be16_get(rtp + 2);
	s32 d;

	if (!s->rx_seen || ssrc != s->rx_ssrc) {
		stream_event_send(s, s->rx_seen ? UCSS_VOICE_EVENT_SSRC :
				  UCSS_VOICE_EVENT_FIRST_RX, rtp);
		s->rx_seen = true;
		s->rx_ssrc = ssrc;
		s->rx_seq_base = seq;
		s->rx_seq_max = seq;
		s->rx_seq_cycles = 0;
		s->rx_jitter = 0;
		s->rx_transit = time_us() / VOICE_US_PER_TS - be32_get(rtp + 4);
		s->stats.pkts_recvd = 0;
		s->stats.bytes_recvd = 0;
	}

	if ((s16)(seq - s->rx_seq_max) > 0) {
		if (seq < s->rx_seq_max)
			s->rx_seq_cycles += VOICE_RTP_SEQ_MOD;
		s->rx_seq_max = seq;
	}

	transit = time_us() / VOICE_US_PER_TS - be32_get(rtp + 4);
	d = transit - s->rx_transit;
	s->rx_transit = transit;
	if (d < 0)
		d = -d;
	s->rx_jitter += d - ((s->rx_jitter + (1 << (VOICE_JITTER_SHIFT - 1))) >>
			     VOICE_JITTER_SHIFT);
	s->stats.pkts_recvd++;
}

static bool rtp_payload_find(const u8 *rtp, u32 len, u32 *off, u32 *end)
{
	u32 pos = VOICE_RTP_HDR, pad;

	if (len < VOICE_RTP_HDR ||
	    rtp[0] >> VOICE_RTP_VERSION_SHIFT != VOICE_RTP_VERSION)
		return false;

	pos += (rtp[0] & VOICE_RTP_CC_MASK) * VOICE_RTP_WORD;
	if (rtp[0] & VOICE_RTP_EXTENSION) {
		if (len < pos + VOICE_RTP_EXT_HDR)
			return false;
		pos += VOICE_RTP_EXT_HDR + be16_get(rtp + pos + 2) * VOICE_RTP_WORD;
	}
	if (pos > len)
		return false;

	if (rtp[0] & VOICE_RTP_PADDING) {
		pad = len > pos ? rtp[len - 1] : 0;
		if (!pad || pad > len - pos)
			return false;
		len -= pad;
	}

	*off = pos;
	*end = len;

	return true;
}

static void stream_rtp_rx(struct voice_stream *s, const u8 *rtp, u32 len)
{
	u32 off, end, ts, pos;
	u8 pt;

	if (!stream_receives(s) || !rtp_payload_find(rtp, len, &off, &end)) {
		s->stats.pkts_dropped++;
		return;
	}

	pt = rtp[1] & VOICE_RTP_PT_MASK;
	if (pt != s->cfg.rx_pt && pt != JBUF_PT_CN && pt != s->cfg.rx_pt_event) {
		s->stats.pkts_dropped++;
		return;
	}

	stream_rx_track(s, rtp);
	if (pt == s->cfg.rx_pt_event) {
		stream_dtmf_rx(s, rtp, rtp + off, end - off);
		return;
	}

	s->stats.bytes_recvd += end - off;
	ts = be32_get(rtp + 4);
	if (pt == JBUF_PT_CN || end - off < JBUF_CN_BYTES_MAX) {
		jbuf_put(&s->jb, ts, be16_get(rtp + 2), JBUF_PT_CN, rtp + off, 0);
		return;
	}

	for (pos = off; pos + VOICE_FRAME_BYTES <= end; pos += VOICE_FRAME_BYTES)
		jbuf_put(&s->jb, ts + (pos - off) / VOICE_FRAME_BYTES * VOICE_FRAME_TS,
			 be16_get(rtp + 2), pt, rtp + pos, VOICE_FRAME_BYTES);
}

static void voice_output_update(void)
{
	bool on = voice_on || voice_play_on || voice_tones_active();
	u32 flags;

	if (on == voice_out_on)
		return;

	flags = cpu_irq_save();
	if (on) {
		memset(&voice_ear.fifo, 0, sizeof(voice_ear.fifo));
		memset(&voice_spk.fifo, 0, sizeof(voice_spk.fifo));
		voice_ear.fifo.wr = VOICE_EAR_PREFILL;
		voice_spk.fifo.wr = VOICE_EAR_PREFILL;
		voice_ear_underruns = 0;
	}
	voice_out_on = on;
	cpu_irq_restore(flags);
}

static void voice_start_engine(void)
{
	u32 flags = cpu_irq_save();

	memset(&voice_mic, 0, sizeof(voice_mic));
	voice_mic_overruns = 0;
	if (!voice_line_on)
		aec_reset();
	voice_on = true;
	cpu_irq_restore(flags);

	voice_output_update();
}

static void voice_engine_update(void)
{
	unsigned int n;

	for (n = 0; n < UCSS_VOICE_STREAMS; n++)
		if (voice_streams[n].running)
			return;

	voice_on = false;
	voice_output_update();
}

/**
 * voice_playback_set() - switch the playback input of the mixer on or off
 * @on: true while the playback stream of the host runs
 */
void voice_playback_set(bool on)
{
	u32 flags = cpu_irq_save();

	memset(&voice_play, 0, sizeof(voice_play));
	voice_play_on = on;
	cpu_irq_restore(flags);

	voice_output_update();
}

static s32 config_check(const struct ucss_voice_config *cfg)
{
	if (cfg->codec > UCSS_VOICE_CODEC_G722 ||
	    cfg->direction > UCSS_VOICE_DIR_INACTIVE ||
	    cfg->ptime_ms < VOICE_FRAME_MS || cfg->ptime_ms > VOICE_PTIME_MAX_MS ||
	    cfg->ptime_ms % VOICE_FRAME_MS)
		return VOICE_EINVAL;

	return 0;
}

static void stream_clock_set(struct voice_stream *s)
{
	s->cfg.cname[UCSS_VOICE_CNAME_LEN - 1] = 0;
	s->ntp = (u64)s->cfg.ntp_sec << VOICE_NTP_FRAC_SHIFT | s->cfg.ntp_frac;
	s->ntp_time_us = time_us();
}

static void stream_coder_start(struct voice_stream *s)
{
	jbuf_init(&s->jb, VOICE_FRAME_TS, TSM_RATE_FACTOR);
	tsm_init(&s->tsm);
	rate_conv_init(&s->up, VOICE_NB_CONV_RATE);
	rate_conv_init(&s->down, VOICE_NB_CONV_RATE);
	g722_init(&s->g722);
	plc_init(&s->plc, s->cfg.codec == UCSS_VOICE_CODEC_G722);
	s->tx_fill = 0;
	s->tx_marker = true;
}

static s32 stream_start(struct voice_stream *s, const void *body, u32 len)
{
	struct ucss_voice_config cfg;
	s32 ret;

	if (len < sizeof(cfg))
		return VOICE_EINVAL;
	memcpy(&cfg, body, sizeof(cfg));

	ret = config_check(&cfg);
	if (ret)
		return ret;
	if (s->running)
		return VOICE_EBUSY;

	memset(s, 0, sizeof(*s));
	s->cfg = cfg;
	s->tx_bytes = cfg.ptime_ms / VOICE_FRAME_MS * VOICE_FRAME_BYTES;
	s->tx_seq = time_us();
	s->tx_ts = cfg.timestamp;
	s->stats.rtt_ms = UCSS_VOICE_RTT_NONE;
	s->rtcp_next_us = time_us() + stream_rtcp_interval_us(s) / 2;
	stream_clock_set(s);
	stream_coder_start(s);

	if (!voice_on)
		voice_start_engine();
	s->running = true;
	voice_band_apply();

	return 0;
}

static s32 stream_update(struct voice_stream *s, const void *body, u32 len)
{
	struct ucss_voice_config cfg;
	bool codec_change;
	s32 ret;

	if (len < sizeof(cfg) || !s->running)
		return VOICE_EINVAL;
	memcpy(&cfg, body, sizeof(cfg));

	ret = config_check(&cfg);
	if (ret)
		return ret;

	codec_change = cfg.codec != s->cfg.codec;
	if (cfg.direction != s->cfg.direction)
		s->tx_marker = true;

	cfg.ssrc = s->cfg.ssrc;
	s->cfg = cfg;
	stream_clock_set(s);
	if (codec_change)
		stream_coder_start(s);
	s->tx_bytes = cfg.ptime_ms / VOICE_FRAME_MS * VOICE_FRAME_BYTES;
	voice_band_apply();

	return 0;
}

static s32 stream_stop(struct voice_stream *s)
{
	if (s->running && s->cfg.rtcp)
		stream_rtcp_send(s, true);
	s->running = false;
	voice_engine_update();
	voice_band_apply();

	return 0;
}

static void voice_tone_play(const struct ucss_voice_tone *tone)
{
	struct tone_program prog = {
		.count = tone->count,
		.loop_from = tone->loop_from,
		.loop = tone->loop,
		.level = tone->level,
		.limit_ms = tone->limit_ms,
	};
	unsigned int n, g;

	for (n = 0; n < tone->count; n++) {
		for (g = 0; g < UCSS_VOICE_TONE_FREQS; g++)
			prog.seg[n].freq[g] = tone->seg[n].freq[g];
		prog.seg[n].ms = tone->seg[n].ms;
	}

	if (tone->count)
		tone_start(&voice_tones[tone->slot], &prog);
	else
		tone_stop(&voice_tones[tone->slot]);
	voice_tone_digit_stop[tone->slot] = tone->stop_on_digit;
	voice_output_update();
}

static s32 voice_tone_set(const void *body, u32 len)
{
	struct ucss_voice_tone tone;

	if (len < sizeof(tone))
		return VOICE_EINVAL;
	memcpy(&tone, body, sizeof(tone));

	if (tone.slot >= UCSS_VOICE_TONE_SLOTS ||
	    tone.count > UCSS_VOICE_TONE_SEGS ||
	    (tone.count && tone.loop_from >= tone.count))
		return VOICE_EINVAL;

	switch (tone.when) {
	case UCSS_VOICE_TONE_NOW:
		voice_tone_play(&tone);
		return 0;
	case UCSS_VOICE_TONE_OFF_HOOK:
		voice_hook_tone = tone;
		return 0;
	default:
		return VOICE_EINVAL;
	}
}

static void voice_line_start(void)
{
	u32 flags = cpu_irq_save();

	memset(&voice_line, 0, sizeof(voice_line));
	dtmf_init(&voice_dtmf);
	if (!voice_on)
		aec_restart();
	voice_line_on = true;
	cpu_irq_restore(flags);

	if (voice_hook_tone.count)
		voice_tone_play(&voice_hook_tone);
}

static s32 voice_hook_set(const void *body, u32 len)
{
	struct ucss_voice_hook hook;
	unsigned int n;

	if (len < sizeof(hook))
		return VOICE_EINVAL;
	memcpy(&hook, body, sizeof(hook));

	if (!!hook.off_hook == voice_line_on)
		return 0;

	if (hook.off_hook) {
		voice_line_start();
		return 0;
	}

	voice_line_on = false;
	voice_line_digit = false;
	for (n = 0; n < UCSS_VOICE_TONE_SLOTS; n++)
		tone_stop(&voice_tones[n]);

	return 0;
}

static s32 stream_dtmf_start(struct voice_stream *s, const void *body, u32 len)
{
	struct ucss_voice_dtmf dtmf;

	if (len < sizeof(dtmf) || !stream_sends(s))
		return VOICE_EINVAL;
	memcpy(&dtmf, body, sizeof(dtmf));

	if (dtmf.event > VOICE_EVENT_MAX || !dtmf.duration_ms ||
	    dtmf.duration_ms > VOICE_EVENT_MS_MAX)
		return VOICE_EINVAL;
	if (s->dtmf.active)
		return VOICE_EBUSY;

	s->dtmf = (struct voice_dtmf) {
		.active = true,
		.event = dtmf.event,
		.volume = dtmf.volume & VOICE_EVENT_VOLUME,
		.total = dtmf.duration_ms * VOICE_TS_PER_MS,
		.end_left = VOICE_EVENT_END_PACKETS,
	};

	return 0;
}

static void stream_stats_reply(struct voice_stream *s,
			       const struct ucss_voice_hdr *req)
{
	u8 body[sizeof(struct ucss_voice_reply) + sizeof(struct ucss_voice_stats)];
	struct ucss_voice_reply reply = { .status = s->running ? 0 : VOICE_EINVAL };
	struct ucss_voice_stats st = s->stats;
	u32 expected = s->rx_seq_cycles + s->rx_seq_max - s->rx_seq_base + 1;

	st.jitter = s->rx_jitter >> VOICE_JITTER_SHIFT;
	st.pkts_lost = s->rx_seen && expected > st.pkts_recvd ?
		       expected - st.pkts_recvd : 0;
	st.erasures = s->jb.stats.erasures;
	st.late = s->jb.stats.late_discarded + s->jb.stats.late_held;
	st.duplicates = s->jb.stats.duplicates;
	st.restarts = s->jb.stats.restarts;
	st.resyncs = s->jb.stats.resyncs;
	st.ear_underruns = voice_ear_underruns;
	st.mic_overruns = voice_mic_overruns;

	memcpy(body, &reply, sizeof(reply));
	memcpy(body + sizeof(reply), &st, sizeof(st));
	voice_send(req->type | UCSS_VOICE_REPLY, req->stream, req->seq, body,
		   sizeof(body));
}

static bool voice_wideband(void)
{
	unsigned int n;

	for (n = 0; n < UCSS_VOICE_STREAMS; n++)
		if (voice_streams[n].running &&
		    voice_streams[n].cfg.codec == UCSS_VOICE_CODEC_G722)
			return true;

	return false;
}

static void voice_band_apply(void)
{
	const struct voice_chain *c = &voice_chains[voice_mode];
	bool wideband = voice_wideband();

	if (c->ear.drc != DRC_NONE)
		drc_makeup_set(&voice_ear.drc, c->ear.drc, wideband);
	if (c->spk.drc != DRC_NONE)
		drc_makeup_set(&voice_spk.drc, c->spk.drc, wideband);
	if (c->send_drc != DRC_NONE)
		drc_makeup_set(&voice_send_drc, c->send_drc, wideband);
}

static void output_apply(struct voice_output *out,
			 const struct voice_rx_chain *c, bool wideband)
{
	eq_init(&out->eq, c->eq);
	drc_init(&out->drc, c->drc, wideband);
	out->on = c->on;
}

static void voice_mode_apply(u8 mode)
{
	const struct voice_chain *c = &voice_chains[mode];
	bool wideband = voice_wideband();

	voice_mode = mode;
	output_apply(&voice_ear, &c->ear, wideband);
	output_apply(&voice_spk, &c->spk, wideband);
	eq_init(&voice_send_eq, c->send_eq);
	drc_init(&voice_send_drc, c->send_drc, wideband);
	voice_send_gain = c->send_gain;
}

/**
 * voice_audio_set() - set the audio mode, the receive volume and the mute
 * @mode: audio mode, a value of enum ucss_pcm_mode; it selects the elements
 *	  of the ear chain, the loudspeaker chain and the send path
 * @volume: receive volume level, 0 to UCSS_VOICE_VOLUME_MAX, in steps of 3 dB
 *	    with unity gain at level 6
 * @mute: true to send silence
 *
 * Return: 0 on success, a negative errno value for a value out of range.
 */
int voice_audio_set(u8 mode, u8 volume, bool mute)
{
	if (mode >= UCSS_PCM_MODE_NUM || volume > UCSS_VOICE_VOLUME_MAX)
		return VOICE_EINVAL;

	if (mode != voice_mode)
		voice_mode_apply(mode);
	voice_receive_gain = voice_volume_gain[volume];
	voice_mic_mute = mute;

	return 0;
}

static void voice_rx(struct rpmsg_ept *ept, u32 src, const void *data, u32 len)
{
	const u8 *body = (const u8 *)data + sizeof(struct ucss_voice_hdr);
	struct ucss_voice_reply reply = { .status = VOICE_EINVAL };
	struct ucss_voice_hdr req;
	struct voice_stream *s;
	u32 body_len;

	(void)ept;

	if (len < sizeof(req))
		return;
	memcpy(&req, data, sizeof(req));
	body_len = len - sizeof(req);
	voice_host_addr = src;

	if (req.stream >= UCSS_VOICE_STREAMS)
		goto reply;
	s = &voice_streams[req.stream];

	switch (req.type) {
	case UCSS_VOICE_RTP:
		stream_rtp_rx(s, body, body_len);
		return;
	case UCSS_VOICE_RTCP:
		stream_rtcp_rx(s, body, body_len);
		return;
	case UCSS_VOICE_STATS:
		stream_stats_reply(s, &req);
		return;
	case UCSS_VOICE_START:
		reply.status = stream_start(s, body, body_len);
		break;
	case UCSS_VOICE_UPDATE:
		reply.status = stream_update(s, body, body_len);
		break;
	case UCSS_VOICE_STOP:
		reply.status = stream_stop(s);
		break;
	case UCSS_VOICE_DTMF:
		reply.status = stream_dtmf_start(s, body, body_len);
		break;
	case UCSS_VOICE_TONE:
		reply.status = voice_tone_set(body, body_len);
		break;
	case UCSS_VOICE_HOOK:
		reply.status = voice_hook_set(body, body_len);
		break;
	}

reply:
	voice_send(req.type | UCSS_VOICE_REPLY, req.stream, req.seq, &reply,
		   sizeof(reply));
}

/**
 * voice_init() - register the voice engine and its ucss-voice endpoint
 */
void voice_init(void)
{
	voice_mode_apply(UCSS_PCM_MODE_IDLE);
	event_register(EVENT_VOICE, voice_event, NULL);
	rpmsg_ept_register(&voice_ept);
}
