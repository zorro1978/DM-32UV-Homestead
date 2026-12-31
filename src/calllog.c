// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded RAM ring buffer of recently heard DMR and analog RX calls.
// Read-only over USB ('l'). No flash writes, no TX, no key material.
#include "calllog.h"
#include "mini.h"

typedef struct __attribute__((packed)) {
	uint32_t hz;
	uint32_t start_ms;
	uint16_t dur_ds;
	uint8_t  src[3];
	uint8_t  dst[3];
	uint8_t  flags;
	uint8_t  cc;
} calllog_slot_t; // 18 bytes x 32 = 576 bytes

static calllog_slot_t ring[CALLLOG_MAX];
static uint32_t total_seq;
static uint8_t  head, count;

static struct {
	uint8_t  on, dmr, group, enc, ts, cc;
	uint32_t dmr_seq, src, dst, hz, start_ms;
} cur;

static void put24(uint8_t p[3], uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
}

static uint32_t get24(const uint8_t p[3])
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}

static void commit_cur(uint32_t now_ms)
{
	if (!cur.on) return;
	uint32_t dur_ms = now_ms - cur.start_ms;
	uint32_t min_ms = cur.dmr ? 100u : 300u; // ignore brief analog squelch kerchunks
	if (dur_ms >= min_ms && cur.hz) {
		uint32_t ds = (dur_ms + 50u) / 100u;
		if (ds > 65535u) ds = 65535u;
		calllog_slot_t *s = &ring[head];
		s->hz = cur.hz;
		s->start_ms = cur.start_ms;
		s->dur_ds = (uint16_t)ds;
		put24(s->src, cur.dmr ? (cur.src & 0xFFFFFFu) : 0u);
		put24(s->dst, cur.dmr ? (cur.dst & 0xFFFFFFu) : 0u);
		uint8_t f = 0;
		if (cur.dmr) {
			f |= CALLLOG_F_DMR;
			if (cur.group) f |= CALLLOG_F_GROUP;
			if (cur.enc)   f |= CALLLOG_F_ENC;
			f |= (uint8_t)((cur.ts & 3u) << CALLLOG_TS_SH);
		}
		s->flags = f;
		s->cc = cur.dmr ? (uint8_t)(cur.cc & 15u) : 0u;
		head = (uint8_t)((head + 1u) % CALLLOG_MAX);
		if (count < CALLLOG_MAX) count++;
		total_seq++;
	}
	cur.on = 0;
}

void calllog_tick(int active, int dmr, uint32_t dmr_seq, uint32_t src, uint32_t dst,
                  int group, int enc, uint8_t ts, uint8_t cc, uint32_t hz, uint32_t now_ms)
{
	if (!active) {
		if (cur.on) commit_cur(now_ms);
		return;
	}
	int same = cur.on && cur.dmr == (uint8_t)(dmr != 0) && cur.hz == hz &&
	           (!dmr || (cur.dmr_seq == dmr_seq && cur.src == src && cur.dst == dst));
	if (!same) {
		if (cur.on) commit_cur(now_ms);
		cur.on = 1;
		cur.dmr = (uint8_t)(dmr != 0);
		cur.dmr_seq = dmr_seq;
		cur.src = src & 0xFFFFFFu;
		cur.dst = dst & 0xFFFFFFu;
		cur.group = (uint8_t)(group != 0);
		cur.enc = (uint8_t)(enc != 0);
		cur.ts = (uint8_t)(ts & 3u);
		cur.cc = (uint8_t)(cc & 15u);
		cur.hz = hz;
		cur.start_ms = now_ms;
	} else if (dmr && enc) {
		cur.enc = 1; // late PI header can reveal encryption mid-call
	}
}

void calllog_clear(void)
{
	memset(ring, 0, sizeof ring);
	memset(&cur, 0, sizeof cur);
	head = 0;
	count = 0;
	total_seq = 0;
}

uint32_t calllog_seq(void) { return total_seq; }
int calllog_count(void) { return (int)count; }

int calllog_get(int age_idx, calllog_entry_t *out)
{
	if (!out || age_idx < 0 || age_idx >= (int)count) return 0;
	int slot = ((int)head - 1 - age_idx + CALLLOG_MAX * 2) % CALLLOG_MAX;
	const calllog_slot_t *s = &ring[slot];
	out->id = total_seq - (uint32_t)age_idx;
	out->src = get24(s->src);
	out->dst = get24(s->dst);
	out->hz = s->hz;
	out->start_ms = s->start_ms;
	out->dur_ds = s->dur_ds;
	out->flags = s->flags;
	out->cc = s->cc;
	return 1;
}
