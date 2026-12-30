// SPDX-License-Identifier: GPL-3.0-or-later
// 1.8-homestead19e: Missed-Call Badge
#include "missed.h"
#include "mini.h"

enum { MC_IDLE, MC_ACTIVE, MC_WAITING };
static mc_t ring[MC_N];
static mc_t cur;
static uint32_t secs, last_boundary;
static uint16_t ms_part, timer;
static uint8_t count, state, selected, viewing, ignored, wake, replay_new;
static uint32_t replay_who;

void mc_reset(void)
{
	memset(ring, 0, sizeof ring); memset(&cur, 0, sizeof cur);
	secs = last_boundary = 0; ms_part = timer = 0;
	count = state = selected = viewing = ignored = wake = 0;
}

static void add(const mc_t *e)
{
	memmove(&ring[1], &ring[0], sizeof ring[0] * (MC_N - 1));
	ring[0] = *e;
	ring[0].at = (e == &cur) ? cur.at : secs;
	ring[0].flags = (uint8_t)((ring[0].flags & MC_REPLAY) | MC_UNSEEN);
	if (count < MC_N) count++;
	if (viewing) {
		// keep PTT on the caller the user had selected
		if (selected + 1 < count) selected++;
		else selected = (uint8_t)(count - 1);
	} else selected = 0;
	wake = 1;
}

static void finish(void)
{
	if (state == MC_WAITING && ((cur.flags & (MC_DARK | MC_MUTED)) || !(cur.flags & MC_TOUCHED))) {
		add(&cur);
		if (viewing) ring[0].flags &= (uint8_t)~MC_UNSEEN;
	}
	state = MC_IDLE; timer = 0;
}

void mc_tick(uint32_t ms, const mc_t *in, uint32_t boundary, int dark, int muted)
{
	uint32_t t = ms_part + ms;
	secs += t / 1000u; ms_part = (uint16_t)(t % 1000u);

	int same = 0;
	if (in && in->kind) {
		if (state == MC_ACTIVE)
			same = cur.kind == in->kind && cur.src == in->src && cur.dst == in->dst &&
			       cur.hz == in->hz && cur.zone == in->zone && cur.idx == in->idx && boundary == last_boundary;
	}
	if (ignored) {
		if (in && in->kind && boundary == last_boundary) return;
		ignored = 0;
	}
	if (state == MC_ACTIVE && !same) {
		if (cur.kind == MC_FM && timer < 500) { state = MC_IDLE; timer = 0; }
		else { state = MC_WAITING; timer = 0; cur.at = secs; }
		// a call that ended: its own waiting time starts now
	} else if (state == MC_WAITING) {
		uint32_t w = timer + ms;
		timer = (uint16_t)(w > MC_WAIT_MS ? MC_WAIT_MS : w);
		if (timer >= MC_WAIT_MS) finish();
	}

	if (in && in->kind) {
		if (state != MC_ACTIVE) {
			if (state == MC_WAITING) finish();	// the next call came: settle the one before
			cur = *in;
			cur.at = secs;
			cur.flags = 0;
			state = MC_ACTIVE; timer = 0;
		} else if (timer < 60000) {
			uint32_t d = timer + ms;
			timer = (uint16_t)(d > 60000 ? 60000 : d);
		}
		if (dark) cur.flags |= MC_DARK;
		if (muted) cur.flags |= MC_MUTED;
	}
	last_boundary = boundary;
	if (replay_new) {
		if (state != MC_IDLE && (cur.kind == MC_PRIVATE || cur.kind == MC_GROUP) && cur.src == replay_who)
			cur.flags |= MC_REPLAY;
		replay_new = 0;
	}
}

void mc_data(const mc_t *e, int dark, int muted)
{
	mc_t c = *e;
	c.flags = (uint8_t)((dark ? MC_DARK : 0) | (muted ? MC_MUTED : 0));
	add(&c);
	if (viewing) ring[0].flags &= (uint8_t)~MC_UNSEEN;
}

void mc_interact(void)
{
	if (state != MC_IDLE) cur.flags |= MC_TOUCHED;
	wake = 0;
}

void mc_view(int on)
{
	viewing = (uint8_t)(on != 0);
	if (!on) return;
	if (state == MC_WAITING) finish();
	for (int i = 0; i < count; i++) ring[i].flags &= (uint8_t)~MC_UNSEEN;
	wake = 0;
}

void mc_view_keep(void) { viewing = 1; }

void mc_clear(void)
{
	memset(ring, 0, sizeof ring);
	count = selected = wake = 0;
	if (state == MC_ACTIVE) ignored = 1;
	state = MC_IDLE; timer = 0;
}

int mc_count(void) { return count; }
int mc_unseen(void)
{
	int n = 0;
	for (int i = 0; i < count; i++) if (ring[i].flags & MC_UNSEEN) n++;
	return n;
}
const mc_t *mc_get(int i) { return i >= 0 && i < count ? &ring[i] : 0; }
uint32_t mc_age(const mc_t *e) { return e ? secs - e->at : 0; }
int mc_selected(void) { return count ? (selected < count ? selected : count - 1) : 0; }
void mc_step(int dir)
{
	if (!count) { selected = 0; return; }
	selected = (uint8_t)((mc_selected() + (dir < 0 ? count - 1 : 1)) % count);
}
void mc_select_newest(void) { selected = 0; }

int mc_led(int emcon, int night) { return mc_unseen() && !emcon && !night; }
int mc_wake_take(void) { int w = wake; wake = 0; return w; }

void mc_replay_changed(int available, uint32_t caller)
{
	for (int i = 0; i < count; i++) ring[i].flags &= (uint8_t)~MC_REPLAY;
	cur.flags &= (uint8_t)~MC_REPLAY;
	replay_new = (uint8_t)(available != 0);
	replay_who = caller;
}
