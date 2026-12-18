// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/jbuf.h>
#include <ucss/string.h>

#define JBUF_NOMINAL		6
#define JBUF_DEPTH_MAX		18
#define JBUF_RESYNC_RUN		3
#define JBUF_TARGET		2
#define JBUF_INTERVAL_PULLS	150
#define JBUF_LATE_LIMIT		3
#define JBUF_GROW_FIRST		960
#define JBUF_GROW_SECOND	480
#define JBUF_GROW_RETURN	60
#define JBUF_GUARD_WINDOW	10
#define JBUF_GUARD_SUM		10
#define JBUF_GUARD_RUN_MAX	2
#define JBUF_GUARD_STEP		120
#define JBUF_SAMPLES_PER_UNIT	80
#define JBUF_SEQ_MAX		0xffff

static bool ts_later(u32 a, u32 b)
{
	return (s32)(a - b) > 0;
}

static void list_insert(struct jbuf_pkt *list, unsigned int *count,
			const struct jbuf_pkt *pkt)
{
	unsigned int i = *count;

	for (; i && ts_later(list[i - 1].ts, pkt->ts); i--)
		list[i] = list[i - 1];
	list[i] = *pkt;
	(*count)++;
}

static void list_shift(struct jbuf_pkt *list, unsigned int *count)
{
	(*count)--;
	memmove(list, &list[1], *count * sizeof(list[0]));
}

static bool queue_holds(const struct jbuf *jb, u32 ts)
{
	unsigned int i;

	for (i = 0; i < jb->depth; i++)
		if (jb->queue[i].ts == ts)
			return true;

	return false;
}

static void interval_reset(struct jbuf *jb)
{
	jb->depth_min_valid = false;
	jb->depth_max = 0;
	jb->late = 0;
	jb->pulls = 0;
}

static void restart(struct jbuf *jb, const struct jbuf_pkt *pkt)
{
	jb->stats.dropped += jb->depth + jb->hold_depth;
	jb->stats.restarts++;
	jb->queue[0] = *pkt;
	jb->depth = 1;
	jb->hold_depth = 0;
	jb->playout = pkt->ts - JBUF_NOMINAL * jb->frame_ts;
	jb->erasure_run = 0;
	jb->delivered_valid = false;
	interval_reset(jb);
	jb->low_count = 0;
	jb->high_count = 0;
}

static void resync(struct jbuf *jb)
{
	unsigned int i;

	for (i = 0; i < jb->depth; i++)
		jb->hold[jb->hold_depth + i] = jb->queue[i];
	jb->depth += jb->hold_depth;
	memcpy(jb->queue, jb->hold, jb->depth * sizeof(jb->queue[0]));
	jb->hold_depth = 0;
	jb->playout = jb->queue[0].ts - jb->frame_ts;
	jb->erasure_run = 0;
	jb->late = 0;
	jb->stats.resyncs++;
}

static void late_put(struct jbuf *jb, const struct jbuf_pkt *pkt)
{
	jb->late++;
	if (jb->delivered_valid && !ts_later(pkt->ts, jb->delivered)) {
		jb->stats.late_discarded++;
		return;
	}

	list_insert(jb->hold, &jb->hold_depth, pkt);
	jb->stats.late_held++;
	if (jb->erasure_run >= JBUF_RESYNC_RUN)
		resync(jb);
}

/**
 * jbuf_put() - give one received frame to the jitter buffer
 * @jb: jitter buffer
 * @ts: RTP timestamp of the frame
 * @seq: RTP sequence number of the packet that holds the frame
 * @pt: RTP payload type of the frame
 * @data: payload of the frame
 * @len: payload length, at most JBUF_FRAME_BYTES
 *
 * Applies the class rules of an arriving packet: restart, late, duplicate or
 * in time. The caller keeps this call and jbuf_pull() atomic against each
 * other.
 */
void jbuf_put(struct jbuf *jb, u32 ts, u16 seq, u8 pt, const u8 *data,
	      unsigned int len)
{
	struct jbuf_pkt pkt = { .ts = ts, .pt = pt, .len = len };
	u32 ahead, behind, dist;

	if (len > JBUF_FRAME_BYTES) {
		jb->stats.dropped++;
		return;
	}
	memcpy(pkt.data, data, len);

	if (jb->seq_valid && seq < jb->seq_last && jb->seq_last != JBUF_SEQ_MAX)
		jb->out_of_order = true;
	jb->seq_last = seq;
	jb->seq_valid = true;

	if (!jb->started) {
		jb->playout = ts - JBUF_NOMINAL * jb->frame_ts;
		jb->started = true;
	}

	ahead = ts - jb->playout;
	behind = jb->playout - ts;
	dist = ahead < behind ? ahead : behind;

	if (dist > jb->frame_ts * JBUF_DEPTH_MAX || dist % jb->frame_ts ||
	    jb->depth + jb->hold_depth >= JBUF_DEPTH_MAX)
		restart(jb, &pkt);
	else if (behind <= ahead)
		late_put(jb, &pkt);
	else if (queue_holds(jb, ts))
		jb->stats.duplicates++;
	else
		list_insert(jb->queue, &jb->depth, &pkt);

	if (jb->depth > jb->depth_max)
		jb->depth_max = jb->depth;
}

static enum jbuf_result playout(struct jbuf *jb, struct jbuf_pkt *pkt)
{
	u32 due = jb->playout + jb->frame_ts;

	jb->playout = due;
	while (jb->depth && ts_later(due, jb->queue[0].ts)) {
		list_shift(jb->queue, &jb->depth);
		jb->stats.dropped++;
	}

	if (!jb->depth || jb->queue[0].ts != due) {
		if (!jb->silence)
			jb->erasure_run++;
		jb->stats.erasures++;
		return JBUF_ERASURE;
	}

	*pkt = jb->queue[0];
	list_shift(jb->queue, &jb->depth);
	jb->delivered = due;
	jb->delivered_valid = true;
	if (!jb->silence) {
		jb->stats.dropped += jb->hold_depth;
		jb->hold_depth = 0;
		jb->erasure_run = 0;
	}

	jb->stats.played++;
	jb->silence = pkt->pt == JBUF_PT_CN || pkt->len < JBUF_CN_BYTES_MAX;

	return jb->silence ? JBUF_COMFORT_NOISE : JBUF_SPEECH;
}

static void request_set(struct jbuf *jb, struct jbuf_request *req, bool insert,
			u32 gap)
{
	req->valid = true;
	req->insert = insert;
	req->gap = gap;
	jb->low_count = 0;
	jb->high_count = 0;
}

static void guard_check(struct jbuf *jb, struct jbuf_request *req)
{
	u32 gap = jb->rate_factor * JBUF_GUARD_STEP;

	if (jb->depth >= JBUF_TARGET || jb->high_count >= jb->low_count ||
	    jb->erasure_run >= JBUF_GUARD_RUN_MAX ||
	    jb->low_count + jb->high_count != JBUF_GUARD_SUM)
		return;

	request_set(jb, req, true, jb->high_count ? gap : 2 * gap);
	jb->stats.guards++;
}

static void grow_return(struct jbuf *jb)
{
	if (!jb->grow_second)
		return;
	if (jb->grow_return)
		jb->grow_return--;
	if (!jb->grow_return)
		jb->grow_second = false;
}

static void interval_decide(struct jbuf *jb, struct jbuf_request *req)
{
	unsigned int low = jb->depth_min_valid ? jb->depth_min : 0;

	if (jb->pulls < JBUF_INTERVAL_PULLS)
		return;

	if (low > JBUF_TARGET && !jb->late && !jb->out_of_order) {
		request_set(jb, req, false, jb->rate_factor *
			    (low - JBUF_TARGET) * JBUF_SAMPLES_PER_UNIT);
		jb->stats.shrinks++;
	} else if (jb->late > JBUF_LATE_LIMIT && jb->depth_max <= JBUF_DEPTH_MAX) {
		request_set(jb, req, true, jb->grow_second ? JBUF_GROW_SECOND :
							     JBUF_GROW_FIRST);
		jb->grow_second = true;
		jb->grow_return = JBUF_GROW_RETURN;
		jb->stats.grows++;
	} else {
		grow_return(jb);
	}

	interval_reset(jb);
	jb->out_of_order = false;
}

static void depth_vote(struct jbuf *jb)
{
	unsigned int *up = jb->depth < JBUF_TARGET ? &jb->low_count :
						     &jb->high_count;
	unsigned int *down = jb->depth < JBUF_TARGET ? &jb->high_count :
						       &jb->low_count;

	if (jb->silence)
		return;
	if (*up < JBUF_GUARD_WINDOW)
		(*up)++;
	if (*down)
		(*down)--;
}

/**
 * jbuf_pull() - take the frame that is due for the next decoder frame
 * @jb: jitter buffer
 * @pkt: takes the frame for JBUF_SPEECH and JBUF_COMFORT_NOISE
 * @req: takes a request to the time-scale modification unit, if the control
 *	 rule gives one at this pull
 *
 * The playout point steps by one frame for each call. After the playout the
 * depth monitor, the low-depth guard and the interval decision run.
 *
 * Return: JBUF_SPEECH, JBUF_COMFORT_NOISE, or JBUF_ERASURE if no frame is
 * due.
 */
enum jbuf_result jbuf_pull(struct jbuf *jb, struct jbuf_pkt *pkt,
			   struct jbuf_request *req)
{
	enum jbuf_result result;

	req->valid = false;
	if (!jb->started) {
		jb->stats.erasures++;
		return JBUF_ERASURE;
	}

	result = playout(jb, pkt);

	jb->pulls++;
	if (!jb->depth_min_valid || jb->depth < jb->depth_min)
		jb->depth_min = jb->depth;
	jb->depth_min_valid = true;

	guard_check(jb, req);
	interval_decide(jb, req);
	depth_vote(jb);

	return result;
}

/**
 * jbuf_init() - put a jitter buffer into its start state
 * @jb: jitter buffer
 * @frame_ts: RTP timestamp units of one frame of 10 ms
 * @rate_factor: sample rate of the decoded signal divided by 8000
 */
void jbuf_init(struct jbuf *jb, u32 frame_ts, unsigned int rate_factor)
{
	memset(jb, 0, sizeof(*jb));
	jb->frame_ts = frame_ts;
	jb->rate_factor = rate_factor;
}
