// SPDX-License-Identifier: GPL-3.0-or-later
// 1.8-homestead19e: Fleet Settings Check. Only fingerprints go on air, never keys.
#pragma once
#include <stdint.h>

#define FC_TRAIL 12
#define FC_ENTRIES 10
enum { FC_RX = 1, FC_TX = 2, FC_CC = 4, FC_TS = 8, FC_ENC = 16, FC_KEY = 32, FC_OTHER = 64, FC_MISSING = 128 };

typedef struct {
	uint32_t rx, tx;
	uint8_t cc, ts, enc, id;
	char fp[13];		// existing one-way key fingerprint, or empty
	char name[17];
} fc_chan_t;

typedef struct {
	uint8_t peer1;		// fleet index + 1; 0 = free
	uint8_t ch;
	uint8_t diff;
	uint8_t flags;		// 1 = notice pending
} fc_entry_t;

int fc_named_id(const char *name);
void fc_encode(const fc_chan_t *c, uint8_t out[FC_TRAIL]);
int fc_is_trailer(const uint8_t *u, int n);
int fc_compare(const fc_chan_t *local, const uint8_t t[FC_TRAIL]);
void fc_reset(void);
int fc_record(int peer, uint8_t ch, int diff);	// 1 when a new mismatch notice is due
int fc_count(void);
const fc_entry_t *fc_get(int i);
int fc_notice(char *out);			// takes one pending notice; out >= 48 bytes
void fc_text(const fc_entry_t *e, char *out);

// supplied by radio.c
int radio_fc_count(void);
int radio_fc_get(int i, fc_chan_t *out);		// i-th checked channel
int radio_fc_find(uint8_t id, fc_chan_t *out);
int radio_fc_sending_ok(void);

int farm_check_opts(void);			// pad6: bit 4 GPS Check Off, bit 5 Fleet Check Off
void farm_check_toggle(int bit);
