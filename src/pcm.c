// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/aec.h>
#include <ucss/cpu.h>
#include <ucss/dclass.h>
#include <ucss/dsp.h>
#include <ucss/event.h>
#include <ucss/io.h>
#include <ucss/irq.h>
#include <ucss/log.h>
#include <ucss/pcm.h>
#include <ucss/rate.h>
#include <ucss/rpmsg.h>
#include <ucss/rsc.h>
#include <ucss/string.h>
#include <ucss/tdm.h>
#include <ucss/time.h>
#include <ucss/voice.h>

#define BMP_BASE		0x08300000
#define BMP_GLOBAL		0x000
#define BMP_BCNT_REF		0x004
#define BMP_BCNT_SREF		0x008
#define BMP_CNT_MOD		0x014
#define BMP_FCNT_MOD		0x054
#define BMP_FCNT_VAL		0x058

#define BMP_GLOBAL_BLRES	0x2
#define BMP_GLOBAL_BITCLK_1152	0x20
#define BMP_CNT_MOD_VALUE	0x01e02d00
#define BMP_FCNT_MOD_VALUE	0x10000000
#define BMP_RESET_US		1000

#define DRT_BASE		0x09000000
#define DRT_GLOBAL		0x00
#define DRT_CDC1_DI12		0x04
#define DRT_CDC1_DI34		0x08
#define DRT_CDC1_DO12		0x10
#define DRT_CDC1_DO34		0x14
#define DRT_CDC1_DO_X		0x18
#define DRT_CDC2_DI12		0x1c
#define DRT_CDC2_DI34		0x20
#define DRT_CDC2_DO12		0x28
#define DRT_CDC2_DO34		0x2c
#define DRT_CDC2_DO_X		0x30
#define DRT_CON			0x34
#define DRT_CODTR		0x38

#define DRT_GLOBAL_ON		BIT(0)
#define DRT_GLOBAL_BLRES	BIT(1)
#define DRT_GLOBAL_FILT1_DIS	BIT(2)
#define DRT_GLOBAL_FILT2_DIS	BIT(3)
#define DRT_CON_VALUE		0x00004214
#define DRT_RESET_TIMEOUT_US	1000
#define DRT_SETTLE_US		5

#define FSI_PRIO		2
#define FSI_WAIT_LOOPS		50
#define FSI_LOG_PERIOD		80000

#define PCM_NATIVE_RATE		32000
#define PCM_AEC_FACTOR		(PCM_NATIVE_RATE / AEC_RATE)

#define PCM_SIDETONE_GAIN_Q15	4079
#define PCM_SIDETONE_POLE_Q15	32446
#define PCM_Q15_SHIFT		15
#define PCM_Q16_SHIFT		16

#define PCM_LINE_VOLUME		6

#define PCM_EINVAL		(-22)
#define PCM_EBUSY		(-16)
#define PCM_ENODEV		(-19)

struct pcm_stream {
	volatile u8 *buf;
	u32 bytes;
	u32 period;
	u32 pos;
	u32 period_fill;
	u32 frames;
	u32 tick_bytes;
	struct rate_conv rc;
	bool open;
	bool aec;
	bool voice;
	volatile bool running;
};

struct pcm_codec {
	uintptr_t di12;
	uintptr_t di34;
	uintptr_t do12;
	uintptr_t do34;
	enum ucss_pcm_stream playback;
	enum ucss_pcm_stream capture;
	bool voice;
};

static const struct pcm_codec pcm_codecs[] = {
	{
		DRT_BASE + DRT_CDC2_DI12, DRT_BASE + DRT_CDC2_DI34,
		DRT_BASE + DRT_CDC2_DO12, DRT_BASE + DRT_CDC2_DO34,
		UCSS_PCM_CODEC2_PLAYBACK, UCSS_PCM_CODEC2_CAPTURE, false,
	},
	{
		DRT_BASE + DRT_CDC1_DI12, DRT_BASE + DRT_CDC1_DI34,
		DRT_BASE + DRT_CDC1_DO12, DRT_BASE + DRT_CDC1_DO34,
		UCSS_PCM_CODEC1_PLAYBACK, UCSS_PCM_CODEC1_CAPTURE, true,
	},
};

static const enum aec_post_mode pcm_aec_modes[UCSS_PCM_MODE_NUM] = {
	[UCSS_PCM_MODE_IDLE] = AEC_POST_HANDSET,
	[UCSS_PCM_MODE_HANDSET] = AEC_POST_HANDSET,
	[UCSS_PCM_MODE_HEADSET] = AEC_POST_HEADSET,
	[UCSS_PCM_MODE_SPEAKER] = AEC_POST_HANDSFREE,
	[UCSS_PCM_MODE_HANDSET_SPEAKER] = AEC_POST_LOUDSPEAKER,
	[UCSS_PCM_MODE_HEADSET_SPEAKER] = AEC_POST_LOUDSPEAKER,
};

struct pcm_route {
	bool ear_codec1;
	bool ear_codec2;
	bool spk_dclass;
	bool ref_spk;
	bool sidetone;
};

static const struct pcm_route pcm_routes[UCSS_PCM_MODE_NUM] = {
	[UCSS_PCM_MODE_HANDSET] = {
		.ear_codec1 = true, .sidetone = true,
	},
	[UCSS_PCM_MODE_HEADSET] = {
		.ear_codec2 = true,
	},
	[UCSS_PCM_MODE_SPEAKER] = {
		.spk_dclass = true, .ref_spk = true,
	},
	[UCSS_PCM_MODE_HANDSET_SPEAKER] = {
		.ear_codec1 = true, .spk_dclass = true, .ref_spk = true,
		.sidetone = true,
	},
	[UCSS_PCM_MODE_HEADSET_SPEAKER] = {
		.ear_codec2 = true, .spk_dclass = true, .ref_spk = true,
	},
};

static struct pcm_stream pcm_streams[UCSS_PCM_STREAM_NUM];
static struct rate_conv pcm_aec_mic_rc;
static struct rate_conv pcm_aec_ref_rc;
static struct rate_conv pcm_ear_rc;
static struct rate_conv pcm_spk_rc;
static s16 pcm_ear[RATE_TICK_SAMPLES];
static s16 pcm_spk[RATE_TICK_SAMPLES];
static volatile u8 pcm_mode;
static s32 pcm_sidetone_last;
static s64 pcm_sidetone_hp;
static s16 pcm_aec_tap[RATE_TICK_SAMPLES];
static volatile u32 pcm_period_pending;
static volatile u32 fsi_count;
static volatile bool fsi_log_due;
static u32 fsi_log_last;
static u32 pcm_host_addr;
static bool pcm_hw_ready;
static struct rate_conv pcm_line_in_rc;
static struct rate_conv pcm_line_out_rc;
static s16 pcm_line_out;

static void pcm_stream_advance(struct pcm_stream *s, unsigned int id)
{
	s->pos += s->tick_bytes;
	if (s->pos >= s->bytes)
		s->pos = 0;

	s->frames += s->tick_bytes / sizeof(s16);
	s->period_fill += s->tick_bytes;
	if (s->period_fill < s->period)
		return;

	s->period_fill = 0;
	pcm_period_pending |= BIT(id);
}

static void pcm_capture(struct pcm_stream *s, unsigned int id, const s16 *in,
			unsigned int count)
{
	s16 out[RATE_TICK_SAMPLES];
	volatile s16 *dst;
	unsigned int i, n;

	if (!s->running)
		return;

	n = rate_decimate(&s->rc, in, count, out);
	dst = (volatile s16 *)(s->buf + s->pos);
	for (i = 0; i < n; i++)
		dst[i] = out[i];

	pcm_stream_advance(s, id);
}

static void pcm_playback(struct pcm_stream *s, unsigned int id, s16 *out)
{
	s16 in[RATE_TICK_SAMPLES];
	volatile s16 *src;
	unsigned int i;

	if (!s->running) {
		memset(out, 0, RATE_TICK_SAMPLES * sizeof(*out));
		return;
	}

	src = (volatile s16 *)(s->buf + s->pos);
	for (i = 0; i < rate_conv_samples(&s->rc); i++)
		in[i] = src[i];

	if (s->voice) {
		voice_play_push(in);
		memset(out, 0, RATE_TICK_SAMPLES * sizeof(*out));
	} else {
		rate_up(&s->rc, in, out);
	}
	pcm_stream_advance(s, id);
}

static void pcm_aec_exchange(struct pcm_stream *s, unsigned int id,
			     const s16 *in, const s16 *echo)
{
	s16 mic[AEC_TICK_SAMPLES], ref[AEC_TICK_SAMPLES], send[AEC_TICK_SAMPLES];

	rate_down(&pcm_aec_mic_rc, in, mic);
	rate_down(&pcm_aec_ref_rc, echo, ref);
	if (UCSS_AEC_TAP) {
		pcm_aec_tap[0] = ref[0];
		pcm_aec_tap[1] = ref[1];
		pcm_aec_tap[2] = mic[0];
		pcm_aec_tap[3] = mic[1];
	}
	aec_push(mic, ref);
	aec_pop(send);
	voice_mic_push(send);

	if (s->aec)
		pcm_capture(s, id, send, AEC_TICK_SAMPLES);
	else
		pcm_capture(s, id, in, RATE_TICK_SAMPLES);
}

static void pcm_mix(s16 *dst, const s16 *src)
{
	unsigned int i;

	for (i = 0; i < RATE_TICK_SAMPLES; i++)
		dst[i] = dsp_clamp(dst[i] + src[i], INT16_MIN, INT16_MAX);
}

static void pcm_voice_tick(void)
{
	const struct pcm_route *route = &pcm_routes[pcm_mode];
	s16 ear[UCSS_VOICE_TICK_SAMPLES], spk[UCSS_VOICE_TICK_SAMPLES];

	if (!voice_output_active()) {
		memset(pcm_ear, 0, sizeof(pcm_ear));
		memset(pcm_spk, 0, sizeof(pcm_spk));
		return;
	}

	voice_out_pop(ear, spk);
	if (route->ear_codec1 || route->ear_codec2)
		rate_up(&pcm_ear_rc, ear, pcm_ear);
	else
		memset(pcm_ear, 0, sizeof(pcm_ear));
	if (route->spk_dclass)
		rate_up(&pcm_spk_rc, spk, pcm_spk);
	else
		memset(pcm_spk, 0, sizeof(pcm_spk));
}

static void pcm_sidetone_mix(const s16 *in, s16 *out)
{
	unsigned int i;
	s32 tone;

	for (i = 0; i < RATE_TICK_SAMPLES; i++) {
		pcm_sidetone_hp = ((s64)(in[i] - pcm_sidetone_last) << PCM_Q16_SHIFT) +
				  ((pcm_sidetone_hp * PCM_SIDETONE_POLE_Q15) >> PCM_Q15_SHIFT);
		pcm_sidetone_last = in[i];
		tone = ((pcm_sidetone_hp >> PCM_Q16_SHIFT) * PCM_SIDETONE_GAIN_Q15) >>
		       PCM_Q15_SHIFT;
		out[i] = dsp_clamp(out[i] + tone, INT16_MIN, INT16_MAX);
	}
}

static void pcm_voice_exchange(const struct pcm_codec *c, const s16 *in,
			       s16 *out)
{
	const struct pcm_route *route = &pcm_routes[pcm_mode];
	struct pcm_stream *cap = &pcm_streams[c->capture];
	s16 echo[RATE_TICK_SAMPLES], feed[RATE_TICK_SAMPLES];

	memcpy(echo, out, sizeof(echo));
	memcpy(feed, out, sizeof(feed));
	pcm_mix(echo, route->ref_spk ? pcm_spk : pcm_ear);
	if (route->spk_dclass)
		pcm_mix(feed, pcm_spk);
	if (route->ear_codec1)
		pcm_mix(out, pcm_ear);

	if (voice_active() || (cap->aec && cap->running))
		pcm_aec_exchange(cap, c->capture, in, echo);
	else
		pcm_capture(cap, c->capture, in, RATE_TICK_SAMPLES);

	dclass_feed(feed);
	if (route->sidetone)
		pcm_sidetone_mix(in, out);
}

static void pcm_codec_exchange(const struct pcm_codec *c)
{
	u32 in12 = readl(c->di12);
	u32 in34 = readl(c->di34);
	s16 in[RATE_TICK_SAMPLES] = {
		(s16)in12, (s16)(in12 >> 16), (s16)in34, (s16)(in34 >> 16),
	};
	struct pcm_stream *cap = &pcm_streams[c->capture];
	s16 out[RATE_TICK_SAMPLES];

	pcm_playback(&pcm_streams[c->playback], c->playback, out);
	if (c->voice) {
		pcm_voice_exchange(c, in, out);
	} else {
		if (pcm_routes[pcm_mode].ear_codec2)
			pcm_mix(out, pcm_ear);
		pcm_capture(cap, c->capture, UCSS_AEC_TAP ? pcm_aec_tap : in,
			    RATE_TICK_SAMPLES);
	}

	writel((u16)out[0] | (u32)(u16)out[1] << 16, c->do12);
	writel((u16)out[2] | (u32)(u16)out[3] << 16, c->do34);
}

static void fsi_fiq(unsigned int line, void *arg)
{
	volatile u32 wait;
	unsigned int i;

	(void)line;
	(void)arg;

	for (wait = 0; wait < FSI_WAIT_LOOPS; wait++)
		;

	pcm_voice_tick();
	for (i = 0; i < ARRAY_SIZE(pcm_codecs); i++)
		pcm_codec_exchange(&pcm_codecs[i]);

	fsi_count++;
	if (fsi_count % FSI_LOG_PERIOD == 0)
		fsi_log_due = true;

	if (pcm_period_pending || fsi_log_due)
		event_post(EVENT_PCM);
}

static void bmp_init(void)
{
	writel(BMP_GLOBAL_BLRES, BMP_BASE + BMP_GLOBAL);
	udelay(BMP_RESET_US);
	writel(BMP_GLOBAL_BITCLK_1152, BMP_BASE + BMP_GLOBAL);
	writel(0, BMP_BASE + BMP_BCNT_REF);
	writel(0, BMP_BASE + BMP_BCNT_SREF);
	writel(BMP_CNT_MOD_VALUE, BMP_BASE + BMP_CNT_MOD);
	writel(BMP_FCNT_MOD_VALUE, BMP_BASE + BMP_FCNT_MOD);
	writel(0, BMP_BASE + BMP_FCNT_VAL);
}

static void drt_codec_select(bool on)
{
	u32 val;

	if (on) {
		writel(0, DRT_BASE + DRT_CDC2_DO12);
		writel(0, DRT_BASE + DRT_CDC2_DO34);
		writel(0, DRT_BASE + DRT_CDC2_DO_X);
		writel(0, DRT_BASE + DRT_CDC1_DO12);
		writel(0, DRT_BASE + DRT_CDC1_DO34);
		writel(0, DRT_BASE + DRT_CDC1_DO_X);
	}

	val = readl(DRT_BASE + DRT_GLOBAL);
	val |= DRT_GLOBAL_FILT1_DIS | DRT_GLOBAL_FILT2_DIS;
	val &= ~DRT_GLOBAL_ON;
	if (on) {
		val &= ~(DRT_GLOBAL_FILT1_DIS | DRT_GLOBAL_FILT2_DIS);
		val |= DRT_GLOBAL_ON;
	}
	writel(val, DRT_BASE + DRT_GLOBAL);

	if (on)
		writel(0, DRT_BASE + DRT_CODTR);
}

static int drt_start(void)
{
	u32 start;

	writel(DRT_GLOBAL_BLRES, DRT_BASE + DRT_GLOBAL);

	start = time_us();
	while (readl(DRT_BASE + DRT_GLOBAL) & DRT_GLOBAL_BLRES)
		if (time_us() - start > DRT_RESET_TIMEOUT_US)
			return -1;

	udelay(DRT_SETTLE_US);
	writel(DRT_CON_VALUE, DRT_BASE + DRT_CON);
	drt_codec_select(false);
	drt_codec_select(true);

	return 0;
}

static void tdm_fiq(unsigned int line, void *arg)
{
	struct pcm_stream *play = &pcm_streams[UCSS_PCM_CODEC1_PLAYBACK];
	s16 ear[UCSS_VOICE_TICK_SAMPLES], spk[UCSS_VOICE_TICK_SAMPLES];
	s16 mic[UCSS_VOICE_TICK_SAMPLES], send[UCSS_VOICE_TICK_SAMPLES];
	s16 unused[RATE_TICK_SAMPLES];
	s16 in;

	(void)line;
	(void)arg;

	in = tdm_exchange(pcm_line_out);
	pcm_playback(play, UCSS_PCM_CODEC1_PLAYBACK, unused);

	rate_interpolate(&pcm_line_in_rc, &in, 1, mic);

	memset(ear, 0, sizeof(ear));
	pcm_line_out = 0;
	if (voice_output_active()) {
		voice_out_pop(ear, spk);
		rate_decimate(&pcm_line_out_rc, ear, UCSS_VOICE_TICK_SAMPLES,
			      &pcm_line_out);
	}

	if (voice_active() || voice_line_active()) {
		aec_push(mic, ear);
		aec_pop(send);
		voice_mic_push(send);
		voice_line_push(send);
	}

	fsi_count++;
	if (fsi_count % FSI_LOG_PERIOD == 0)
		fsi_log_due = true;

	if (pcm_period_pending || fsi_log_due)
		event_post(EVENT_PCM);
}

static int pcm_tdm_init(void)
{
	static const struct irq_line line = {
		.mode = IRQ_MODE_FIQ,
		.prio = FSI_PRIO,
		.trigger = IRQ_TRIGGER_EDGE,
		.handler = tdm_fiq,
	};

	if (!rsc_clock_rate(RSC_CLOCK_BMP) || !rsc_clock_rate(RSC_CLOCK_RTC)) {
		log_printf("pcm: no BMP or RTC clock from the host\n");
		return -1;
	}

	rate_conv_init(&pcm_line_in_rc, UCSS_VOICE_RATE);
	rate_conv_init(&pcm_line_out_rc, UCSS_VOICE_RATE);
	voice_audio_set(UCSS_PCM_MODE_LINE, PCM_LINE_VOLUME, false);
	pcm_mode = UCSS_PCM_MODE_LINE;

	bmp_init();
	if (irq_setup(IRQ_LINE_BMP_FSI, &line))
		return -1;

	tdm_open();
	fsi_log_last = time_us();
	irq_enable(IRQ_LINE_BMP_FSI);
	log_printf("pcm: BMP %u Hz, TDM line path, frame FIQ on\n",
		   rsc_clock_rate(RSC_CLOCK_BMP));

	return 0;
}

static int pcm_hw_init(void)
{
	static const struct irq_line line = {
		.mode = IRQ_MODE_FIQ,
		.prio = FSI_PRIO,
		.trigger = IRQ_TRIGGER_EDGE,
		.handler = fsi_fiq,
	};

	if (rsc_host_get()->audio == RSC_AUDIO_TDM)
		return pcm_tdm_init();

	if (!rsc_clock_rate(RSC_CLOCK_BMP) || !rsc_clock_rate(RSC_CLOCK_DRT) ||
	    !rsc_clock_rate(RSC_CLOCK_RTC)) {
		log_printf("pcm: no BMP, DRT or RTC clock from the host\n");
		return -1;
	}

	bmp_init();
	if (irq_setup(IRQ_LINE_BMP_FSI, &line))
		return -1;

	if (drt_start()) {
		log_printf("pcm: DRT reset does not end\n");
		return -1;
	}

	if (rsc_clock_rate(RSC_CLOCK_DCLASS))
		dclass_open(rsc_clock_rate(RSC_CLOCK_DCLASS));
	else
		log_printf("pcm: no D-class clock from the host\n");

	fsi_log_last = time_us();
	irq_enable(IRQ_LINE_BMP_FSI);
	log_printf("pcm: BMP %u Hz, DRT started, frame FIQ on\n",
		   rsc_clock_rate(RSC_CLOCK_BMP));

	return 0;
}

static void pcm_reply(struct rpmsg_ept *ept, const struct ucss_pcm_hdr *req,
		      s32 status)
{
	u8 buf[sizeof(struct ucss_pcm_hdr) + sizeof(struct ucss_pcm_reply)];
	struct ucss_pcm_hdr hdr = *req;
	struct ucss_pcm_reply rsp = { .status = status };

	hdr.type |= UCSS_PCM_REPLY;
	memcpy(buf, &hdr, sizeof(hdr));
	memcpy(buf + sizeof(hdr), &rsp, sizeof(rsp));
	rpmsg_send(ept, pcm_host_addr, buf, sizeof(buf));
}

static s32 pcm_open(struct pcm_stream *s, unsigned int id, const void *body,
		    u32 len)
{
	struct ucss_pcm_open op;
	struct rate_conv rc;
	u32 flags, tick;
	bool aec;

	if (len < sizeof(op))
		return PCM_EINVAL;

	memcpy(&op, body, sizeof(op));
	if (rate_conv_init(&rc, op.rate))
		return PCM_EINVAL;

	tick = rate_conv_samples(&rc) * sizeof(s16);
	if (!op.buf_addr || !op.buf_bytes || !op.period_bytes ||
	    op.buf_bytes % tick || op.period_bytes % tick ||
	    op.period_bytes > op.buf_bytes)
		return PCM_EINVAL;

	if (s->open)
		return PCM_EBUSY;

	aec = id == UCSS_PCM_CODEC1_CAPTURE && op.rate <= AEC_RATE;
	if (aec && rate_conv_init(&rc, op.rate * PCM_AEC_FACTOR))
		return PCM_EINVAL;

	flags = cpu_irq_save();
	s->rc = rc;
	s->aec = aec;
	s->voice = id == UCSS_PCM_CODEC1_PLAYBACK && op.rate == UCSS_VOICE_RATE;
	s->tick_bytes = tick;
	s->buf = (volatile u8 *)(uintptr_t)op.buf_addr;
	s->bytes = op.buf_bytes;
	s->period = op.period_bytes;
	s->pos = 0;
	s->period_fill = 0;
	s->frames = 0;
	s->running = false;
	s->open = true;
	cpu_irq_restore(flags);

	return 0;
}

static s32 pcm_trigger(struct pcm_stream *s, bool run)
{
	u32 flags;

	if (!s->open)
		return PCM_EINVAL;

	flags = cpu_irq_save();
	if (run) {
		s->pos = 0;
		s->period_fill = 0;
	}
	if (run && s->aec && !voice_active())
		aec_reset();
	s->running = run;
	cpu_irq_restore(flags);

	if (s->voice)
		voice_playback_set(run);

	return 0;
}

static s32 pcm_close(struct pcm_stream *s)
{
	bool playing = s->voice && s->running;
	u32 flags = cpu_irq_save();

	s->running = false;
	s->open = false;
	s->buf = NULL;
	cpu_irq_restore(flags);

	if (playing)
		voice_playback_set(false);

	return 0;
}

static s32 pcm_audio_set(const void *body, u32 len)
{
	struct ucss_pcm_audio audio;
	u32 flags;

	if (len < sizeof(audio))
		return PCM_EINVAL;

	memcpy(&audio, body, sizeof(audio));
	if (audio.mode >= UCSS_PCM_MODE_NUM)
		return PCM_EINVAL;

	flags = cpu_irq_save();
	pcm_mode = audio.mode;
	aec_mode_set(pcm_aec_modes[audio.mode]);
	cpu_irq_restore(flags);

	return voice_audio_set(audio.mode, audio.volume, audio.mute);
}

static void pcm_rx(struct rpmsg_ept *ept, u32 src, const void *data, u32 len)
{
	const u8 *body = (const u8 *)data + sizeof(struct ucss_pcm_hdr);
	struct ucss_pcm_hdr req;
	struct pcm_stream *s;
	s32 status;

	if (len < sizeof(req))
		return;

	memcpy(&req, data, sizeof(req));
	pcm_host_addr = src;

	if (req.stream >= UCSS_PCM_STREAM_NUM) {
		pcm_reply(ept, &req, PCM_EINVAL);
		return;
	}

	if (!pcm_hw_ready) {
		pcm_reply(ept, &req, PCM_ENODEV);
		return;
	}

	if (req.type == UCSS_PCM_AUDIO) {
		pcm_reply(ept, &req, pcm_audio_set(body, len - sizeof(req)));
		return;
	}

	s = &pcm_streams[req.stream];

	switch (req.type) {
	case UCSS_PCM_OPEN:
		status = pcm_open(s, req.stream, body, len - sizeof(req));
		break;
	case UCSS_PCM_START:
		status = pcm_trigger(s, true);
		break;
	case UCSS_PCM_STOP:
		status = pcm_trigger(s, false);
		break;
	case UCSS_PCM_CLOSE:
		status = pcm_close(s);
		break;
	default:
		status = PCM_EINVAL;
		break;
	}

	pcm_reply(ept, &req, status);
}

static struct rpmsg_ept pcm_ept = {
	.name = UCSS_PCM_NAME,
	.cb = pcm_rx,
};

static void pcm_period_send(unsigned int id)
{
	u8 buf[sizeof(struct ucss_pcm_hdr) + sizeof(struct ucss_pcm_period)];
	struct ucss_pcm_hdr hdr = { .type = UCSS_PCM_PERIOD, .stream = id };
	struct ucss_pcm_period per = {
		.pos = pcm_streams[id].pos,
		.frames = pcm_streams[id].frames,
	};

	memcpy(buf, &hdr, sizeof(hdr));
	memcpy(buf + sizeof(hdr), &per, sizeof(per));
	rpmsg_send(&pcm_ept, pcm_host_addr, buf, sizeof(buf));
}

static void pcm_event(void *arg)
{
	unsigned int id;
	u32 pending, flags, now;
	struct tdm_stats tdm;
	bool log_due;

	(void)arg;

	flags = cpu_irq_save();
	pending = pcm_period_pending;
	pcm_period_pending = 0;
	log_due = fsi_log_due;
	fsi_log_due = false;
	cpu_irq_restore(flags);

	for (id = 0; id < UCSS_PCM_STREAM_NUM; id++)
		if (pending & BIT(id) && pcm_streams[id].running)
			pcm_period_send(id);

	if (!log_due)
		return;

	now = time_us();
	if (pcm_mode == UCSS_PCM_MODE_LINE) {
		tdm_stats_get(&tdm);
		log_printf("pcm: %u frame interrupts, %u us for the last %u, TDM rx empty %u extra %u, tx extra %u\n",
			   fsi_count, now - fsi_log_last, FSI_LOG_PERIOD,
			   tdm.rx_empty, tdm.rx_extra, tdm.tx_extra);
	} else {
		log_printf("pcm: %u frame interrupts, %u us for the last %u, %u D-class fills\n",
			   fsi_count, now - fsi_log_last, FSI_LOG_PERIOD,
			   dclass_fill_count());
	}
	fsi_log_last = now;
}

/**
 * pcm_init() - start the frame interrupt and register the ucss-pcm endpoint
 *
 * Needs the BMP, DRT and RTC clocks from the host. Without them the
 * endpoint answers every request with -ENODEV.
 */
void pcm_init(void)
{
	event_register(EVENT_PCM, pcm_event, NULL);
	rate_conv_init(&pcm_aec_mic_rc, AEC_RATE);
	rate_conv_init(&pcm_aec_ref_rc, AEC_RATE);
	rate_conv_init(&pcm_ear_rc, UCSS_VOICE_RATE);
	rate_conv_init(&pcm_spk_rc, UCSS_VOICE_RATE);
	pcm_hw_ready = !pcm_hw_init();
	rpmsg_ept_register(&pcm_ept);
}
