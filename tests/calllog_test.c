// SPDX-License-Identifier: GPL-3.0-or-later
// Focused ASan+UBSan test for calllog ring buffer + USB 'l' command handler.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "port.h"
#include "radio.h"
#include "ui.h"
#include "dmr.h"
#include "contacts.h"
#include "farm.h"
#include "calllog.h"

radio_view_t rv;
int dmr_nmsg;
dmr_msg_t dmr_msgs[DMR_NMSG];
uint32_t dmr_msg_seq, dmr_pos_seq;
uint32_t farm_fleet_slot_id(int i){static const uint32_t ids[FARM_FLEET_N]={101,102,103,104,105};return (i>=0&&i<FARM_FLEET_N)?ids[i]:0;}
static int mode = PORT_PC;
static uint32_t now_ms = 10000;
static uint8_t pc_reply_buf[1040];
static uint8_t out[1030];
static int outn;
static uint8_t outcmd;

static void reply(uint8_t cmd, const uint8_t *p, int n) {
	if (n > 1030 || n < 0) abort();
	outcmd = cmd; outn = n; memcpy(out, p, (size_t)n);
}
int port_mode(void) { return mode; }
int farm_emcon_is_on(void) { return 0; }
int farm_sec_is_stunned(void) { return 0; }
int radio_call_ready(void) { return 1; }
int radio_monitoring(void) { return 0; }
uint32_t radio_dmr_id_now(void) { return 101; }
uint32_t radio_tx_hz(void) { return 446000000u; }
uint32_t radio_quick_tg(void) { return 100; }
int radio_dst_group(void) { return 1; }
uint32_t radio_farm_ms(void) { return now_ms; }
int radio_text_send_to(const char *t, uint32_t d, int g) { (void)t; (void)d; (void)g; return 0; }
int contacts_count(void) { return 0; }
int contacts_get(int i, contact_t *c) { (void)i; (void)c; return 0; }
const farm_nbr_t *farm_nbr_entry(int i) { (void)i; return 0; }
const dmr_pos_t *dmr_pos_of(uint32_t id) { (void)id; return 0; }

#include "dispatch.inc"

static int checks, fails;
#define CK(cond, msg) do { checks++; if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static void send_l(const uint8_t *p, int n) {
	outn = -1; outcmd = 0;
	CK(hd_dispatch('l', p, n) == 1, "l handled");
	CK(outcmd == 'l' && outn >= 0, "l reply cmd");
}

int main(void) {
	calllog_clear();

	// 1. Empty log
	uint8_t off = 0;
	send_l(&off, 1);
	CK(outn == 16 && !memcmp(out, "HDL1", 4), "empty header");
	CK(hd_get32(out + 4) == 0 && hd_get32(out + 8) == now_ms, "empty seq/now");
	CK(out[12] == 0 && out[13] == 0 && out[14] == 0, "empty counts");

	// 2. Malformed inputs & non-PC mode
	send_l(0, 0); CK(outn == 1 && out[0] == 0, "reject len 0");
	uint8_t bad2[2] = {0, 0}; send_l(bad2, 2); CK(outn == 1 && out[0] == 0, "reject len 2");
	off = 1; send_l(&off, 1); CK(outn == 1 && out[0] == 0, "reject offset > total");
	mode = PORT_KISS; off = 0; send_l(&off, 1); CK(outn == 1 && out[0] == 0, "reject non-PC mode");
	mode = PORT_PC;

	// 3. DMR call with late PI encryption + concurrent poll during active RX
	calllog_tick(1, 1, 1, 200101u, 9990u, 1, 0, 2, 1, 443725000u, 10000u);
	off = 0; send_l(&off, 1);
	CK(outn == 16 && out[12] == 0, "in-progress call not prematurely committed");
	calllog_tick(1, 1, 1, 200101u, 9990u, 1, 1, 2, 1, 443725000u, 12500u); // late PI enc=1
	calllog_tick(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 14350u); // 4.35s -> 44 ds
	CK(calllog_count() == 1 && calllog_seq() == 1, "1 DMR call committed");
	now_ms = 15000u; off = 0; send_l(&off, 1);
	CK(outn == 16 + 24 && out[12] == 1 && out[14] == 1, "1 record page");
	const uint8_t *r = out + 16;
	CK(hd_get32(r) == 1 && hd_get32(r + 4) == 200101u && hd_get32(r + 8) == 9990u, "DMR ids");
	CK(hd_get32(r + 12) == 443725000u && hd_get32(r + 16) == 10000u, "DMR hz/start");
	uint16_t dur_ds = (uint16_t)(r[20] | (r[21] << 8));
	CK(dur_ds == 44, "DMR duration 4.4s");
	CK((r[22] & CALLLOG_F_DMR) && (r[22] & CALLLOG_F_GROUP) && (r[22] & CALLLOG_F_ENC), "DMR flags");
	CK(((r[22] >> CALLLOG_TS_SH) & 3) == 2 && r[23] == 1, "DMR ts/cc");

	// 4. Analog kerchunk (<300 ms) ignored, real analog call (>=300 ms) logged
	calllog_tick(1, 0, 0, 0, 0, 0, 0, 0, 0, 146820000u, 20000u);
	calllog_tick(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 20200u); // 200ms ignored
	CK(calllog_count() == 1, "analog kerchunk ignored");
	calllog_tick(1, 0, 0, 0, 0, 0, 0, 0, 0, 146820000u, 21000u);
	calllog_tick(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 24500u); // 3.5s -> 35 ds
	CK(calllog_count() == 2 && calllog_seq() == 2, "analog call logged");
	off = 0; send_l(&off, 1);
	CK(outn == 16 + 48 && hd_get32(out + 16) == 2 && hd_get32(out + 16 + 4) == 0 && hd_get32(out + 16 + 12) == 146820000u && out[16 + 22] == 0, "analog newest");

	// 5. Wraparound past 32 entries (record 50 more calls -> total seq 52, count 32)
	for (uint32_t i = 0; i < 50; i++) {
		uint32_t t0 = 30000u + i * 2000u;
		calllog_tick(1, 1, 10 + i, 300000u + i, 100u + (i & 3), 0, (int)(i & 1), 1, (uint8_t)(i & 15), 462550000u, t0);
		calllog_tick(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, t0 + 1200u);
	}
	CK(calllog_count() == 32 && calllog_seq() == 52, "wraparound count=32 seq=52");

	// 6. Full pagination across all offsets 0..32 + reject 33
	for (int o = 0; o <= 32; o++) {
		off = (uint8_t)o;
		send_l(&off, 1);
		int want = 32 - o; if (want > CALLLOG_PAGE) want = CALLLOG_PAGE;
		CK(outn == 16 + 24 * want && out[12] == 32 && out[13] == o && out[14] == want, "page shape");
		for (int j = 0; j < want; j++) {
			uint32_t id = hd_get32(out + 16 + 24 * j);
			CK(id == 52u - (uint32_t)o - (uint32_t)j, "monotonic id order");
		}
	}
	off = 33; send_l(&off, 1); CK(outn == 1 && out[0] == 0, "reject offset 33");

	// 7. Clear works
	calllog_clear();
	CK(calllog_count() == 0 && calllog_seq() == 0, "clear resets");

	printf("calllog_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
