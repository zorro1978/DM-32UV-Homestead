// SPDX-License-Identifier: GPL-3.0-or-later
// 1.8-homestead19e: Missed-Call Badge. The last five missed calls, in RAM only.
#pragma once
#include <stdint.h>

#define MC_N 5
#define MC_WAIT_MS 5000u
#define MC_NO_TIME 0xFFFFu
#define MC_VFO 0xFFu
enum { MC_NONE, MC_PRIVATE, MC_GROUP, MC_FM, MC_CALLME };
enum { MC_UNSEEN = 1, MC_REPLAY = 2, MC_DARK = 4, MC_MUTED = 8, MC_TOUCHED = 16 };

typedef struct {
	uint32_t src, dst, hz, tx;	// caller, destination, the channel's base receive and transmit frequencies
	uint32_t at;			// seconds since start when it ended
	uint16_t idx;
	uint16_t clock;			// local minute of the day from GPS time, or MC_NO_TIME
	uint8_t zone;			// MC_VFO: the VFO
	uint8_t kind;
	uint8_t cc;			// DMR colour code (bits 0-3), time slot 2 (bit 4), repeater mode (bits 5-6)
	uint8_t flags;
} mc_t;

void mc_reset(void);
// incoming: the call heard now, or 0. boundary changes when a DMR call ends or a new one begins.
void mc_tick(uint32_t ms, const mc_t *incoming, uint32_t boundary, int dark, int muted);
void mc_data(const mc_t *entry, int dark, int muted);
void mc_interact(void);
void mc_view(int viewing);
void mc_view_keep(void);
void mc_clear(void);
int mc_count(void);
int mc_unseen(void);
const mc_t *mc_get(int i);		// 0 = newest
uint32_t mc_age(const mc_t *e);		// seconds
int mc_selected(void);
void mc_step(int dir);
void mc_select_newest(void);
int mc_led(int emcon, int night);	// 1: the missed-call LED pattern may show
int mc_wake_take(void);
void mc_replay_changed(int available, uint32_t caller);

// radio.c: the receiver's side and the talk-back
void radio_mc_tick(uint32_t ms, int dark, int muted);
int radio_mc_ptt(const mc_t *e);	// switch to that entry's channel and transmit to its caller
const char *radio_mc_channel(const mc_t *e, char *buf);
