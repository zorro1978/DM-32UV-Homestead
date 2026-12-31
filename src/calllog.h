// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded RAM ring buffer of recently heard DMR and analog RX calls.
// Read-only over USB ('l'). No flash writes, no TX, no key material.
#pragma once
#include <stdint.h>

#define CALLLOG_MAX   32
#define CALLLOG_PAGE  16

#define CALLLOG_F_DMR   0x01u
#define CALLLOG_F_GROUP 0x02u
#define CALLLOG_F_ENC   0x04u
#define CALLLOG_TS_SH   4u

typedef struct {
	uint32_t id;       // monotonic call sequence (1..N)
	uint32_t src;      // DMR source ID (0 for analog)
	uint32_t dst;      // DMR dest/TG (0 for analog)
	uint32_t hz;       // RX frequency in Hz
	uint32_t start_ms; // radio uptime ms at call start
	uint16_t dur_ds;   // duration in tenths of a second (0.1 s)
	uint8_t  flags;    // bit0:dmr bit1:group bit2:enc bits4..5:ts
	uint8_t  cc;       // DMR color code 0..15 (0 for analog)
} calllog_entry_t;

void     calllog_tick(int active, int dmr, uint32_t dmr_seq, uint32_t src, uint32_t dst,
                      int group, int enc, uint8_t ts, uint8_t cc, uint32_t hz, uint32_t now_ms);
void     calllog_clear(void);
uint32_t calllog_seq(void);
int      calllog_count(void);
int      calllog_get(int age_idx, calllog_entry_t *out); // age_idx 0 = newest
