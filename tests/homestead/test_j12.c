// 1.8-homestead12 Comprehensive Test Suite (All 5 Farm Suite Features + Over-the-Air DMR Loopback)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint32_t sim_ticks = 100000;
uint32_t board_ticks(void) { return sim_ticks; }
void delay_ms(uint32_t ms) { (void)ms; }
void delay_us(uint32_t us) { (void)us; }

static volatile uint32_t dummy_reg[256];
static volatile uint32_t *host_reg(uint32_t a) { return &dummy_reg[(a >> 2) & 255]; }

#include "rf.h"
#include "flash.h"
#include "settings.h"
#include "geo.h"
#include "farm.h"

rf_status_t rf = { 'A', 446000000u, 0, 0, 55, 0, -85, 0, 0, 0, 0, 0 };
int tx_policy_ok(uint32_t hz, int digital) { (void)hz; (void)digital; return 1; }
static int last_dmr_tx_power = -1;
void rf_dmr(int on, uint32_t hz) { (void)on; (void)hz; }
void rf_dmr_tx_setup(uint32_t hz, int power) { (void)hz; last_dmr_tx_power = power; }
int rf_dmr_key(int on) { (void)on; return 1; }
int rf_dmr_level(void) { return rf.dbm; }
int rf_rssi(void) { return rf.dbm; }
void rf_dmr_b_reset(void) {}
void rf_dmr_b_set(int a, int b) { (void)a; (void)b; }
uint16_t cal_modcal(uint32_t hz) { (void)hz; return 0; }
uint8_t cal_tx_center(void) { return 0; }
void irq_set(int n, void (*fn)(void)) { (void)n; (void)fn; }
void irq_enable(int n, int on) { (void)n; (void)on; }
void irq_on(void) {}
uint32_t irq_off(void) { return 0; }
void irq_restore(uint32_t p) { (void)p; }
int codec_ready(void) { return 1; }
void codec_decode(const uint8_t *in, int16_t *out) { (void)in; memset(out, 0, 320); }
void codec_encode(const int16_t *in, uint8_t *out) { (void)in; memset(out, 0, 9); }
void voice_init(void) {}
void voice_idle_check(void) {}
void voice_put(const int16_t *pcm, int n) { (void)pcm; (void)n; }
int voice_get(int16_t *pcm, int n) { memset(pcm, 0, (size_t)n * 2); return n; }
void voice_stop(void) {}
void voice_rx_end(void) {}
void voice_tx_start(void) {}
void voice_tx_stop(void) {}
int voice_room_frames(int f) { (void)f; return 1; }
void voice_out(const int16_t *pcm) { (void)pcm; }
int ambe_decode(const uint8_t frame[9], uint8_t bits[49]) { (void)frame; memset(bits, 0, 49); return 0; }
void ambe_encode(const uint8_t bits[49], uint8_t frame[9]) { (void)bits; memset(frame, 0, 9); }
int crypt_tx_on(void) { return 0; }
uint8_t crypt_tx_begin(uint32_t s, uint8_t pi[10], uint32_t d) { (void)s; (void)pi; (void)d; return 0; }
void crypt_tx_frame(uint8_t *b, int sf, int fn) { (void)b; (void)sf; (void)fn; }
void crypt_tx_late(uint8_t *v, int sf, int n) { (void)v; (void)sf; (void)n; }
void crypt_rx_new(int e) { (void)e; }
void crypt_rx_call(int e) { (void)e; }
void crypt_rx_pi(const volatile uint8_t *pi) { (void)pi; }
void crypt_rx_burst_a(uint32_t ms) { (void)ms; }
int crypt_rx_frame(uint8_t *b, int br, int f) { (void)b; (void)br; (void)f; return 1; }
int crypt_rx_state(void) { return 0; }
void led_rx(int on) { (void)on; }
void led_tx(int on) { (void)on; }
void c7_dmr_enter(uint8_t tc, uint16_t mc, int cc, int any) { (void)tc; (void)mc; (void)cc; (void)any; }
void c7_dmr_cc(int cc, int any) { (void)cc; (void)any; }
void c7_dmr_leave(void) {}
void c7_rx_way(void) {}

// Simulated 4 KB flash sector for FLASH_FARM_COV
static uint8_t sim_cov_flash[4096];
static int sim_cov_flash_saves;
int flash_read(uint32_t addr, void *buf, uint32_t len) {
	if (addr == FLASH_FARM_COV && len <= sizeof sim_cov_flash) { memcpy(buf, sim_cov_flash, len); return 1; }
	memset(buf, 0xFF, len);
	return 1;
}
int flash_save(uint32_t addr, const void *buf, uint32_t len) {
	if (addr == FLASH_FARM_COV && len <= sizeof sim_cov_flash) {
		memset(sim_cov_flash, 0xFF, sizeof sim_cov_flash);
		memcpy(sim_cov_flash, buf, len);
		sim_cov_flash_saves++;
		return 1;
	}
	return 0;
}

#include "hw.h"
#undef REG
#define REG(a) (*host_reg((uint32_t)(a)))
#define key_t dmr_key_t
#include "dmr.c"
#undef key_t

static int fails = 0, passes = 0;
#define CHECK(cond, msg) do { if (cond) { passes++; printf("  PASS: %s\n", msg); } else { fails++; printf("  FAIL: %s\n", msg); } } while (0)

static void deliver_tx_to_rx(uint32_t rx_id, int rssi) {
	uint8_t sbd[48][12], sbt[48];
	int snb = nb;
	memcpy(sbd, bd, sizeof sbd);
	memcpy(sbt, bt, sizeof sbt);
	txing = 0;
	dmr_set_my_id(rx_id);
	rf.dbm = rssi;
	dmr_diag.lvl = (int16_t)rssi;
	for (int i = 0; i < snb; i++) {
		if (sbt[i] == 0x60) data_header(sbd[i]);
		else if (sbt[i] == 0x70) data_block(sbd[i], 12);
	}
	last_burst_t = board_ticks();
}

int main(void) {
	memset(sim_cov_flash, 0xFF, sizeof sim_cov_flash);
	active = 1; txing = 0; want_ts = 1; repeater = 0;

	CHECK(sizeof(saved_t) == 2120, "sizeof(saved_t) == 2120 preserved");

	// =========================================================================
	// FEATURE 1: Link-Margin Auto-Power
	// =========================================================================
	printf("=== 1. Link-Margin Auto-Power ===\n");
	int pwr = -1;
	farm_autopwr_set_on(0);
	farm_autopwr_note_rssi(0, 3, 0, -70, 1000);
	CHECK(!farm_autopwr_get(0, 3, 0, 1000, &pwr), "Off by default -> returns 0 (channel default)");

	farm_autopwr_set_on(1);
	CHECK(farm_autopwr_get(0, 3, 0, 1000, &pwr) && pwr == 0, "Strong (-70 dBm) -> Low (0)");
	farm_autopwr_note_rssi(0, 3, 0, -82, 2000);
	CHECK(farm_autopwr_get(0, 3, 0, 2000, &pwr) && pwr == 0, "Hysteresis: -82 dBm stays Low");
	farm_autopwr_note_rssi(0, 3, 0, -88, 3000);
	CHECK(farm_autopwr_get(0, 3, 0, 3000, &pwr) && pwr == 1, "Medium (-88 dBm) -> Med (1)");
	farm_autopwr_note_rssi(0, 3, 0, -78, 4000);
	CHECK(farm_autopwr_get(0, 3, 0, 4000, &pwr) && pwr == 1, "Hysteresis: -78 dBm stays Med");
	farm_autopwr_note_rssi(0, 3, 0, -108, 5000);
	CHECK(farm_autopwr_get(0, 3, 0, 5000, &pwr) && pwr == 2, "Weak (-108 dBm) -> High (2)");
	farm_autopwr_note_rssi(0, 3, 0, -100, 6000);
	CHECK(farm_autopwr_get(0, 3, 0, 6000, &pwr) && pwr == 2, "Hysteresis: -100 dBm stays High");
	CHECK(!farm_autopwr_get(0, 3, 0, 6000 + FARM_APWR_STALE_MS + 1, &pwr), "Stale (>5 min) falls back to channel default");
	farm_autopwr_note_rssi(0, 3, 0, -72, 400000);
	CHECK(farm_autopwr_get(0, 3, 0, 400000, &pwr) && pwr == 0, "Fresh strong signal -> Low");
	farm_autopwr_manual_lock(0, 3, 0);
	CHECK(!farm_autopwr_get(0, 3, 0, 400000, &pwr), "SK2 manual lock overrides Auto-Power");

	// =========================================================================
	// FEATURE 2: Silent Check-In Watch
	// =========================================================================
	printf("=== 2. Silent Check-In Watch ===\n");
	uint32_t dst = 0, tid = 0, iv = 0, rem = 0; int st = 0;
	farm_watch_set(1000002, 15u * 60000u);
	farm_watch_tick(10u * 60000u);
	farm_watch_get(&tid, &iv, &rem, &st);
	CHECK(st == FARM_WATCH_ARMED && rem == 5u * 60000u, "Watch armed with 5m remaining");
	farm_watch_heard(1000002);
	farm_watch_get(&tid, &iv, &rem, &st);
	CHECK(st == FARM_WATCH_ARMED && rem == 15u * 60000u, "Voice RX from target resets countdown to 15m");
	farm_watch_tick(15u * 60000u);
	CHECK(farm_watch_take_ping(&dst) && dst == 1000002, "Expiry queues silent LRRP ping #1");
	farm_watch_tick(FARM_WATCH_RETRY_MS);
	CHECK(farm_watch_take_ping(&dst) && dst == 1000002, "15 s no-reply queues retry ping #2");
	farm_watch_tick(FARM_WATCH_RETRY_MS);
	CHECK(farm_watch_alert_take(&tid) && tid == 1000002, "Missed retry fires CHECK-IN MISSED alert");
	CHECK(farm_watch_alert_active(&tid) && tid == 1000002, "Alert stays persistent until dismissed");
	farm_watch_heard(1000002);
	CHECK(!farm_watch_alert_active(&tid), "Target reply clears alert and re-arms watch");

	// =========================================================================
	// FEATURE 3: Passive Farm Coverage & Best-Band Advisor
	// =========================================================================
	printf("=== 3. Passive Farm Coverage & Best-Band Advisor ===\n");
	farm_cov_init();
	CHECK(farm_cov_total_samples() == 0, "Fresh flash starts with 0 samples");
	farm_cov_record_bearing(151820000u, -95, 180, 2414);
	farm_cov_record_bearing(462550000u, -84, 180, 3862);
	int diff = 0;
	int best_s = farm_cov_best_band(4, &diff);
	CHECK(best_s == FARM_BAND_UHF && diff == 11, "South sector: UHF wins by +11 dB");
	farm_cov_record_bearing(146520000u, -78, 45, 3218);
	farm_cov_record_bearing(446000000u, -83, 45, 1609);
	int best_ne = farm_cov_best_band(1, &diff);
	CHECK(best_ne == FARM_BAND_VHF && diff == 5, "NE sector: VHF wins by +5 dB");
	CHECK(sim_cov_flash_saves == 0 && !farm_cov_save_if_dirty(0), "Zero flash writes before lazy threshold");
	CHECK(farm_cov_save_if_dirty(1) && sim_cov_flash_saves == 1, "Forced flush writes 1 flash sector");
	const farm_cov_bucket_t *sb = farm_cov_bucket(4, FARM_BAND_UHF);
	CHECK(sb->count == 1 && sb->max_mi10 == 24, "UHF South max distance = 2.4 mi (24 tenths)");
	farm_cov_clear();
	CHECK(farm_cov_total_samples() == 0, "Clear log resets all 16 buckets and saves");

	// =========================================================================
	// FEATURE 4: GPS-Free Find-Radio Beacon (Over-the-Air WXB + Target/Req)
	// =========================================================================
	printf("=== 4. GPS-Free Find-Radio Beacon ===\n");
	dmr_set_my_id(1000001);
	CHECK(dmr_send_find_beacon(446000000u, 2, 1000002, 1000001, 1), "WXB Beacon-Start TX succeeded");
	int pre_b = 0; for (int i = 0; i < nb; i++) if (bt[i] == 0x30) pre_b++;
	CHECK(pre_b == 16, "WXB Beacon-Start uses 16 preamble CSBKs for DW/battery-saver wake");
	uint32_t seq0 = dmr_farm_ev.seq;
	deliver_tx_to_rx(1000002, -82);
	CHECK(dmr_farm_ev.seq == seq0 + 1 && dmr_farm_ev.kind == 'B' && dmr_farm_ev.from == 1000001, "Target Radio 2 received WXB START ('B')");
	farm_bcn_set_enabled(1);
	CHECK(farm_bcn_target_start(dmr_farm_ev.from, 10000), "Target beacon started (60 s timer)");
	int chirp = 0, rf_due = 0; uint32_t req = 0;
	farm_bcn_target_tick(500, &chirp, &rf_due, &req);
	CHECK(chirp == 1 && rf_due == 1 && req == 1000001, "First chirp + RF pulse fires after 400 ms");
	last_dmr_tx_power = 99;
	CHECK(dmr_send_find_beacon(446000000u, 2, 1000001, 1000002, 3), "WXB Beacon-Pulse TX succeeded");
	CHECK(last_dmr_tx_power == 0, "Beacon RF pulse strictly forced to LOW power (0)");
	farm_find_start(1000002, 10000);
	uint32_t seq1 = dmr_farm_ev.seq;
	deliver_tx_to_rx(1000001, -74);
	CHECK(dmr_farm_ev.seq == seq1 + 1 && dmr_farm_ev.kind == 'P' && dmr_farm_ev.from == 1000002, "Requester received WXB PULSE ('P')");
	farm_find_note_rssi(dmr_farm_ev.from, dmr_farm_ev.rssi, 11000);
	int frssi = 0, fpeak = 0; uint32_t fpulses = 0, fage = 0;
	CHECK(farm_find_state(&frssi, &fpeak, &fpulses, &fage, 12000) && frssi == -74 && fpeak == -74 && fpulses == 1, "Requester proximity tracks -74 dBm, peak -74, 1 pulse");
	CHECK(farm_find_beep_hz(-74) > farm_find_beep_hz(-110), "Audio beep pitch rises as RSSI climbs");
	farm_bcn_target_tick(60000, &chirp, &rf_due, &req);
	CHECK(!farm_bcn_target_active(0), "Target beacon hard auto-stops at 60 s");
	farm_bcn_target_start(1000001, 80000);
	CHECK(farm_bcn_target_active(0), "Target beacon re-started");
	farm_bcn_target_stop();
	CHECK(!farm_bcn_target_active(0), "Key press / WXB STOP cancels target beacon immediately");

	// =========================================================================
	// FEATURE 5: 1-Key Silent Status Pings (WXS + Embedded GPS + Auto-ACK + Non-Collision)
	// =========================================================================
	printf("=== 5. 1-Key Silent Status Pings ===\n");
	dmr_set_my_id(1000001);
	int32_t lat2 = 4000080, lon2 = -8733660;
	CHECK(dmr_send_status_ping(446000000u, 1, 1000002, 1000001, FARM_STAT_OMW, 1, lat2, lon2), "WXS ON MY WAY + GPS TX succeeded");
	uint32_t msg_before = dmr_msg_seq;
	uint32_t ev_before = dmr_ev.seq;
	uint32_t seq2 = dmr_farm_ev.seq;
	deliver_tx_to_rx(1000002, -79);
	CHECK(dmr_farm_ev.seq == seq2 + 1 && dmr_farm_ev.kind == 'S' && dmr_farm_ev.code == FARM_STAT_OMW && dmr_farm_ev.has_gps == 1, "Target received WXS ON MY WAY with embedded GPS");
	const dmr_pos_t *dp = dmr_pos_of(1000001);
	CHECK(dp && dp->lat_e5 == lat2 && dp->lon_e5 == lon2, "Embedded GPS updated dmr_pos[] immediately");
	CHECK(dmr_msg_seq == msg_before && dmr_ev.seq == ev_before, "WXS packet did NOT collide with DMR SMS or LRRP events");
	CHECK(!strcmp(farm_status_label(FARM_STAT_COPY), "COPY") && !strcmp(farm_status_label(FARM_STAT_OMW), "ON MY WAY") && !strcmp(farm_status_label(FARM_STAT_CALL), "CALL ME"), "All 3 status labels match");
	sim_ticks += 200u * TICK_MS;
	CHECK(dmr_farm_reply_poll(446000000u, 1, 1, 0, 0, 0), "Target auto-ACKed WXS Status Ping");
	uint32_t seq3 = dmr_farm_ev.seq;
	deliver_tx_to_rx(1000001, -81);
	CHECK(dmr_farm_ev.seq == seq3 + 1 && dmr_farm_ev.kind == 'A' && dmr_farm_ev.code == FARM_STAT_OMW, "Sender received WXS Delivered ACK ('A')");

	printf("\nTEST_J12 SUMMARY: %d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}
