// SPDX-License-Identifier: GPL-3.0-or-later
// Host unit tests for 1.8-homestead19c:
// 2. simplex reply clip fix (post-TX receive slot sync release, direct mode only)
// 3. base fixed-position fallback (FCV6 pad6 bit 0, Home waypoint, fixed flag)
// 4. AES fade-at-start rescue (also in tests/crypt_test.c)
// 5. stuck-PTT detector setting (FCV6 pad6 bit 1, default On)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include "farm.h"
#include "crypt.h"
#include "settings.h"
#include "rf.h"
#include "gps.h"

saved_t saved;
rf_status_t rf;
gps_t gps;
static uint32_t fake_ticks = 20000u;
uint32_t board_ticks(void) { fake_ticks += 137u; return fake_ticks; }
uint32_t settings_seq(void) { return 9u; }
void settings_dirty(void) {}
static uint8_t fake_flash[4096];
int flash_read(uint32_t addr, void *buf, uint32_t n) { (void)addr; memcpy(buf, fake_flash, n < sizeof fake_flash ? n : sizeof fake_flash); return 1; }
int flash_save(uint32_t addr, const void *buf, uint32_t n) { (void)addr; memcpy(fake_flash, buf, n < sizeof fake_flash ? n : sizeof fake_flash); return 1; }

static int checks, failed;
#define CHECK(c, m) do { checks++; if (c) printf("ok   %s\n", m); else { printf("FAIL %s\n", m); failed++; } } while (0)

static uint32_t crc32_local(const void *data, uint32_t len)
{
	const uint8_t *p = data;
	uint32_t c = 0xFFFFFFFFu;
	for (uint32_t i = 0; i < len; i++) {
		c ^= p[i];
		for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
	}
	return ~c;
}

static char *slurp(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
	char *s = malloc((size_t)n + 1);
	if (fread(s, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(s); return 0; }
	s[n] = 0; fclose(f);
	return s;
}
static int count(const char *s, const char *needle) { int n = 0; for (const char *p = s; (p = strstr(p, needle)); p += strlen(needle)) n++; return n; }

int main(void)
{
	// ---- 2. simplex reply clip: source-level check of the three end-of-list writes ----
	char *dmr = slurp("src/dmr.c");
	CHECK(dmr != 0, "src/dmr.c readable");
	if (dmr) {
		CHECK(strstr(dmr, "static uint32_t txrx_last_burst(void) { return repeater ? 0u : 0x800000u; }") != 0,
		      "reply clip: last-burst write releases the RX slot sync (0x800000) in direct mode only");
		CHECK(count(dmr, "C7(0x408) = txrx_last_burst();") == 3, "reply clip: voice terminator, data list end and raw list end all use it");
		CHECK(strstr(dmr, "0xC00000u") == 0, "reply clip: the transmit slot sync is never released there (0xC00000 not used)");
		free(dmr);
	}

	// ---- 3./5. defaults on a blank store ----
	memset(fake_flash, 0xFF, sizeof fake_flash);
	farm_cov_reset_cache();
	farm_cov_init();
	CHECK(!farm_fixed_pos_on(), "fixed pos: default Off");
	CHECK(farm_stuck_ptt_on(), "stuck-PTT: default On");
	CHECK(sizeof(farm_store_v6_t) == offsetof(farm_store_v6_t, crc) + sizeof(uint32_t), "FCV6 layout unchanged (no trailing padding)");

	// a store written by homestead19b: pad6 = 0 -> same defaults
	farm_fixed_pos_set(0);
	((farm_store_v6_t *)fake_flash)->pad6 = 0;
	{
		farm_store_v6_t *st = (farm_store_v6_t *)fake_flash;
		st->crc = crc32_local(st, (uint32_t)offsetof(farm_store_v6_t, crc));
	}
	farm_cov_reset_cache(); farm_cov_init();
	CHECK(!farm_fixed_pos_on() && farm_stuck_ptt_on(), "a homestead19b store (pad6 = 0) loads as fixed pos Off, stuck-PTT On");

	// fixed position needs the option and a saved Home waypoint and no live fix
	int32_t la = 0, lo = 0;
	CHECK(!farm_fixed_pos_apply(0, &la, &lo), "fixed pos Off: no substitution");
	farm_fixed_pos_set(1);
	CHECK(farm_fixed_pos_on(), "fixed pos: switched On");
	CHECK(!farm_fixed_pos_apply(0, &la, &lo), "fixed pos On but Home waypoint not saved: no substitution");
	CHECK(farm_wp_set(0, 4071280, -7404800), "Home waypoint saved");
	la = lo = 0;
	CHECK(farm_fixed_pos_apply(0, &la, &lo) && la == 4071280 && lo == -7404800, "fixed pos On, no fix, Home saved: Home position used");
	la = 1; lo = 2;
	CHECK(!farm_fixed_pos_apply(1, &la, &lo) && la == 1 && lo == 2, "live fix: never replaced by Home");
	CHECK(farm_stuck_ptt_on(), "fixed pos setting leaves stuck-PTT On");

	// persistence across reload
	farm_stuck_ptt_set(0);
	farm_cov_reset_cache(); farm_cov_init();
	CHECK(farm_fixed_pos_on() && !farm_stuck_ptt_on(), "both settings persist across reload (fixed On, stuck-PTT Off)");
	farm_fixed_pos_set(0);
	farm_cov_reset_cache(); farm_cov_init();
	CHECK(!farm_fixed_pos_on() && !farm_stuck_ptt_on(), "fixed pos Off persists, stuck-PTT stays Off");
	farm_stuck_ptt_set(1);
	farm_cov_reset_cache(); farm_cov_init();
	CHECK(!farm_fixed_pos_on() && farm_stuck_ptt_on(), "stuck-PTT back On persists");
	CHECK(((farm_store_v6_t *)fake_flash)->magic == 0x46435636u, "store still FCV6 (no new layout)");

	// ---- 3. packet flag plumbing (source-level) ----
	dmr = slurp("src/dmr.c");
	if (dmr) {
		CHECK(count(dmr, "farm_fixed_pos_apply(") == 3, "fixed pos: applied to the LRRP reply, status ping and farm reply poll");
		CHECK(count(dmr, "FARM_POS_FIXED") >= 7, "fixed pos: flag bit 0x08 set on TX and read on RX (status, status ack, link acks)");
		free(dmr);
	}

	// ---- 4. AES fade-at-start rescue: dropped first burst A ----
	{
		uint8_t key[32]; for (int i = 0; i < 32; i++) key[i] = (uint8_t)(0x5A ^ i * 3);
		crypt_set(PRIV_AES256, 0, 9, key, 1);
		uint8_t pi[10]; crypt_tx_begin(77, pi, 91);
		uint8_t orig[49], air[4][49];
		for (int i = 0; i < 49; i++) orig[i] = (uint8_t)(i % 3 == 1);
		for (int sf = 0; sf < 4; sf++) { memcpy(air[sf], orig, 49); crypt_tx_frame(air[sf], sf, 0); }
		int bad = 0;
		crypt_rx_new(1); crypt_rx_pi(pi); crypt_rx_pi_time(2000);
		for (int sf = 1; sf < 4; sf++) {	// superframe 0 lost
			crypt_rx_burst_a(2000u + 60u + 360u * (uint32_t)sf);
			uint8_t b[49]; memcpy(b, air[sf], 49); crypt_rx_frame(b, 1, 0);
			if (memcmp(b, orig, 49)) bad++;
		}
		CHECK(!bad, "AES: first burst lost, later superframes decrypt to the plaintext");
		bad = 0;
		crypt_rx_new(1); crypt_rx_pi(pi); crypt_rx_pi_time(2000);
		for (int sf = 0; sf < 4; sf++) {
			crypt_rx_burst_a(2000u + 60u + 360u * (uint32_t)sf);
			uint8_t b[49]; memcpy(b, air[sf], 49); crypt_rx_frame(b, 1, 0);
			if (memcmp(b, orig, 49)) bad++;
		}
		CHECK(!bad, "AES: normal call still decrypts");
	}

	// ---- 5. stuck-PTT detector wiring (source-level) ----
	char *rc = slurp("src/radio.c");
	if (rc) {
		CHECK(strstr(rc, "ui_toast(\"PTT STUCK?\")") != 0, "stuck-PTT: shows PTT STUCK?");
		CHECK(strstr(rc, "farm_distress_tx_active() || farm_duress_tx_active()") != 0, "stuck-PTT: skipped during Distress / Duress");
		CHECK(strstr(rc, "radio_sending_data() || hot_on") != 0, "stuck-PTT: skipped for data TX (farm replies, Voice Relay, WX, texts)");
		CHECK(count(rc, "stuck_tick(ms);") == 2, "stuck-PTT: runs while transmitting on DMR and on FM");
		free(rc);
	}

	printf("homestead19c_test: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
