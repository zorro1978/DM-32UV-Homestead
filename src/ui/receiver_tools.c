// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Manuel - EA7JRS
// WaveX DM-32: Tools > VOR, as the VOR list of the APRS LoRa+ app. The VOR nearest to you (OurAirports, src/vor_db.h)
// with distance, bearing and whether it is over the radio horizon; OK tunes one (AM, the air band) with the Morse
// decoder on; its page compares the ident heard with the one expected, draws the expected one in dots and dashes, and
// gives the radial you are on and the way to it, worked out from the GPS (the radio can't measure a radial: that needs
// the 30 Hz tone and the 9960 Hz subcarrier, which its 8 kHz voice-filtered audio doesn't carry). # sends the compass
// there (GO TO). Without a position: the ident heard on the frequency tuned, as before.
#include "receiver_tools.h"
#include "analog.h"
#include "chrome.h"
#include "fmath.h"
#include "fonts.h"
#include "format.h"
#include "geo.h"
#include "gps.h"
#include "mini.h"
#include "morse.h"
#include "navigation.h"
#include "preferences.h"
#include "radio.h"
#include "rf.h"
#include "route.h"
#include "settings.h"
static struct {
	uint32_t last, same, refresh_ms;
} counter;

static void fcount_render(int full)
{
	char t[80], *p;
	if (full) {
		app_title("Freq counter");
		gfx_text_c(&f_tiny, SAFE_W / 2, 262, "Key up a radio close to this one", C_DIM, C_BG);
		gfx_text_c(&f_tiny, SAFE_W / 2, 278, "Experimental: OK tunes to it", C_DIM, C_BG);
		gfx_round(CARD_X, 70, CARD_W, 120, 14, C_CARD, C_BG);
	}
	uint32_t raw0d = 0, raw0e = 0; int v = rf_counter_read(&raw0d, &raw0e);
	if (v > 0 && (uint32_t)v == counter.last) counter.same++; else counter.same = 0;
	if (v > 0) counter.last = (uint32_t)v;
	if (counter.last) { p = put_freq(t, counter.last * 10u, 4); put_s(p, " MHz"); } else put_s(t, "Listening...");
	gfx_text_box(&f_big, CARD_X + 6, 96, CARD_W - 12, 40, (CARD_W - 12 - gfx_text_w(&f_big, t)) / 2, 4, t, counter.same >= 2 ? C_GREEN : C_DIM, C_CARD);
	p = put_s(t, "0D "); for (int i = 12; i >= 0; i -= 4) *p++ = "0123456789ABCDEF"[(raw0d >> i) & 15];
	p = put_s(p, "  0E "); for (int i = 12; i >= 0; i -= 4) *p++ = "0123456789ABCDEF"[(raw0e >> i) & 15]; *p = 0;
	gfx_text_box(&f_tiny, CARD_X + 6, 156, CARD_W - 12, 20, (CARD_W - 12 - gfx_text_w(&f_tiny, t)) / 2, 4, t, C_DIM, C_CARD);
}

void fcount_open(void)
{
	counter.last = 0;
	counter.same = 0;
	rf_counter(1);
}

void fcount_draw(void) { fcount_render(1); }
void fcount_leave(void) { rf_counter(0); }

void fcount_tick(uint32_t ms)
{
	if ((counter.refresh_ms += ms) < 250) return;
	counter.refresh_ms = 0;
	fcount_render(0);
}

void fcount_key(int key)
{
	if (key != K_OK || !counter.last) return;
	int was = vfo_clean();
	fcount_leave();
	radio_vfo(counter.last * 10u);
	ui_open_home();
	vfo_clean_note(was);
}
