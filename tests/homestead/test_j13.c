// 1.8-homestead13 Comprehensive Unit & Over-the-Air DMR Loopback Test Suite (All 11 Features)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint32_t sim_ticks = 1000000;
uint32_t board_ticks(void) { return sim_ticks; }
void delay_ms(uint32_t ms) { (void)ms; }
void delay_us(uint32_t us) { (void)us; }

static volatile uint32_t dummy_reg[256];
static volatile uint32_t *host_reg(uint32_t a) { return &dummy_reg[(a >> 2) & 255]; }

#include "rf.h"
#include "gps.h"
#include "flash.h"
#include "settings.h"
#include "geo.h"
#include "crypt.h"
#include "farm.h"

rf_status_t rf = { .section = 'A', .hz = 446000000u, .dbm = -85 };
gps_t gps;
saved_t saved;
int battery_raw = 3900, battery_flag = 0;
uint32_t settings_seq(void) { return 42; }
void settings_dirty(void) {}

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
void codec_decode(const uint8_t in[49], int16_t out[160]) { (void)in; memset(out, 0, 320); }
void codec_encode(const int16_t in[160], uint8_t out[49]) { (void)in; memset(out, 0, 49); }
void led_rx(int on) { (void)on; }
void led_tx(int on) { (void)on; }
void c7_dmr_enter(uint8_t tc, uint16_t mc, int cc, int any) { (void)tc; (void)mc; (void)cc; (void)any; }
void c7_dmr_cc(int cc, int any) { (void)cc; (void)any; }
void c7_dmr_leave(void) {}
void c7_rx_way(void) {}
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

// Simulated 4 KB flash sector for FLASH_FARM_COV
static uint8_t sim_flash[4096];
static int sim_flash_writes = 0;
int flash_read(uint32_t addr, void *buf, uint32_t len) {
	if (addr != FLASH_FARM_COV || len > sizeof sim_flash) return 0;
	memcpy(buf, sim_flash, len);
	return 1;
}
int flash_save(uint32_t addr, const void *buf, uint32_t len) {
	if (addr != FLASH_FARM_COV || len > sizeof sim_flash) return 0;
	memset(sim_flash, 0xFF, sizeof sim_flash);
	memcpy(sim_flash, buf, len);
	sim_flash_writes++;
	return 1;
}
int flash_erase(uint32_t addr) { if (addr == FLASH_FARM_COV) memset(sim_flash, 0xFF, sizeof sim_flash); return 1; }
int flash_program(uint32_t addr, const void *buf, uint32_t len) { return flash_save(addr, buf, len); }

// Include real dmr.c with host_reg hook for over-the-air loopback testing
#include "hw.h"
#undef REG
#define REG(a) (*host_reg((uint32_t)(a)))
#define key_t dmr_key_t
#include "dmr.c"
#undef key_t

static int pass_cnt = 0, fail_cnt = 0;
#define CHK(cond, msg) do { 	if (cond) { pass_cnt++; } 	else { fail_cnt++; printf("FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); } } while (0)

// Pump dmr.c's tx_buf bursts into rx_data_burst as if received over the air
static void ota_deliver(uint32_t rx_my_id, int rx_rssi_dbm)
{
	uint8_t sbd[48][12], sbt[48];
	int snb = nb;
	memcpy(sbd, bd, sizeof sbd);
	memcpy(sbt, bt, sizeof sbt);
	txing = 0;
	dmr_set_my_id(rx_my_id);
	rf.dbm = (int16_t)rx_rssi_dbm;
	dmr_diag.lvl = (int16_t)rx_rssi_dbm;
	for (int i = 0; i < snb; i++) {
		if (sbt[i] == 0x60) data_header(sbd[i]);
		else if (sbt[i] == 0x70) data_block(sbd[i], 12);
	}
	last_burst_t = board_ticks();
}

static uint32_t crc32_local(const void *data, uint32_t len) {
	const uint8_t *p = data;
	uint32_t c = 0xFFFFFFFFu;
	for (uint32_t i = 0; i < len; i++) {
		c ^= p[i];
		for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
	}
	return ~c;
}

int main(void)
{
	// Invariant 0: saved_t size MUST remain 2120 bytes
	CHK(sizeof(saved_t) == 2120, "sizeof(saved_t) == 2120");

	// Setup AES-256 test key (dummy test vector, never a real user key)
	static const uint8_t test_key[32] = {
		0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87,0x98,0xA9,0xBA,0xCB,0xDC,0xED,0xFE,0x0F,
		0xA1,0xB2,0xC3,0xD4,0xE5,0xF6,0x07,0x18,0x29,0x3A,0x4B,0x5C,0x6D,0x7E,0x8F,0x90
	};
	static const uint8_t wrong_key[32] = {
		0xFF,0xEE,0xDD,0xCC,0xBB,0xAA,0x99,0x88,0x77,0x66,0x55,0x44,0x33,0x22,0x11,0x00,
		0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,0x10
	};
	crypt_set(PRIV_AES256, 0, 1, test_key, 1);
	active = 1;

	// ---- TEST 1: Silent 1-Tap Link Check (WXL) + Speed/Heading + Silent Target + Anti-Loop ----
	{
		uint32_t ev_before = dmr_farm_ev.seq;
		int sent = dmr_send_link_check(446000000u, 1, 1000001u, 1000002u);
		uint8_t req_seq = dmr_farm_last_tx_seq();
		CHK(sent == 1, "WXL request TX succeeded");
		farm_link_start(1000001u, req_seq);
		CHK(farm_link_state()->state == FARM_LINK_WAIT, "Link check state WAIT");

		// Deliver WXL 0x01 to Radio 1 (target): MUST be 100% silent (no farm_ev_push!)
		ota_deliver(1000001u, -89);
		CHK(dmr_farm_ev.seq == ev_before, "WXL target RX is 100% silent (no UI/audio event)");
		CHK(link_ack_to == 1000002u && link_ack_rssi == -89, "WXL target queued silent ACK with -89 dBm");

		// Advance 200ms and poll target auto-ACK with GPS + 34 mph S
		sim_ticks += 200u * TICK_MS;
		dmr_farm_set_motion(34, 8);	// 34 mph S
		int ack_tx = dmr_farm_reply_poll(446000000u, 1, 1, 1, 4000000, -8733720);
		CHK(ack_tx == 1, "WXL target sent silent ACK");

		// Deliver WXL 0x02 ACK back to Radio 2 (requester) at -86 dBm
		ota_deliver(1000002u, -86);
		CHK(dmr_farm_ev.seq == ev_before + 1 && dmr_farm_ev.kind == 'L', "Requester received WXL ACK");
		CHK(dmr_farm_ev.rssi == -86 && dmr_farm_ev.param == -89, "Both local (-86) & remote (-89) RSSI captured");
		CHK(dmr_farm_ev.has_gps == 1 && dmr_farm_ev.spd_mph == 34 && dmr_farm_ev.hdg16 == 8, "WXL ACK carried GPS + 34mph S");
		int matched = farm_link_on_ack(dmr_farm_ev.from, dmr_farm_ev.code, dmr_farm_ev.rssi, dmr_farm_ev.param,
		                               dmr_farm_ev.has_gps, dmr_farm_ev.spd_mph, dmr_farm_ev.hdg16);
		CHK(matched == 1 && farm_link_state()->state == FARM_LINK_OK, "Link Check state -> LINK OK");

		// Anti-loop rate-limit: immediate second WXL request within 2s must NOT queue ACK
		dmr_send_link_check(446000000u, 1, 1000001u, 1000002u);
		ota_deliver(1000001u, -88);
		CHK(link_ack_to == 0, "WXL 2s anti-loop guard blocked storm");

		// Timeout -> NO LINK
		farm_link_start(1000003u, 99);
		CHK(farm_link_tick(3000u) == 0 && farm_link_state()->state == FARM_LINK_WAIT, "Link check still waiting at 3s");
		CHK(farm_link_tick(1500u) == 1 && farm_link_state()->state == FARM_LINK_NONE, "Link check timed out -> NO LINK");
	}

	// ---- TEST 2: Flash v1 ("FCOV") -> v2 ("FCV2") Migration + Persistence ----
	{
		memset(sim_flash, 0xFF, sizeof sim_flash);
		farm_cov_store_t v1;
		memset(&v1, 0, sizeof v1);
		v1.magic = 0x46434F56u;	// homestead12 FCOV
		v1.seq = 7;
		v1.b[2][FARM_BAND_UHF].count = 5;
		v1.b[2][FARM_BAND_UHF].rssi_sum = -410;
		v1.b[2][FARM_BAND_UHF].max_mi10 = 18;
		v1.crc = crc32_local(&v1, (uint32_t)(sizeof v1 - sizeof v1.crc));
		memcpy(sim_flash, &v1, sizeof v1);

		farm_cov_reset_cache();
		farm_cov_init();
		CHK(farm_cov_bucket(2, FARM_BAND_UHF)->count == 5, "Migrated homestead12 v1 coverage bucket cleanly");
		CHK(farm_cov_bucket(2, FARM_BAND_UHF)->max_mi10 == 18, "Migrated homestead12 v1 max distance");
		CHK(farm_gf_cfg()->enabled == 0 && farm_wp_count() == 0, "v1 migration initialized v2 fields to defaults");

		// Save waypoint + geofence + anchor + night mode -> upgrades to v2 and survives reload
		CHK(farm_wp_set(0, 4000000, -8733720) == 1, "Saved Home waypoint");
		CHK(farm_wp_set(4, 4001480, -8731860) == 1, "Saved Fence waypoint");
		farm_link_anchor_set(1000001u);
		farm_night_set_mode(FARM_NIGHT_AUTO);
		farm_gf_cfg_t gc = *farm_gf_cfg();
		gc.enabled = 1; gc.mode = 2; gc.radius_idx = 1; gc.trigger = FARM_GF_TRIG_BOTH;	// Home WP, 0.5mi
		farm_gf_set(&gc);

		farm_cov_reset_cache();
		farm_cov_init();
		CHK(farm_cov_bucket(2, FARM_BAND_UHF)->count == 5, "v2 reload preserved coverage");
		CHK(farm_wp_count() == 2 && farm_wp_get(0)->lat_e5 == 4000000, "v2 reload preserved waypoints");
		CHK(farm_link_anchor_get() == 1000001u, "v2 reload preserved link anchor");
		CHK(farm_night_get_mode() == FARM_NIGHT_AUTO, "v2 reload preserved night mode");
		CHK(farm_gf_cfg()->enabled == 1 && farm_gf_cfg()->mode == 2, "v2 reload preserved geofence");
	}

	// ---- TEST 3: GPS Geofence (Arrive/Leave/Hysteresis/Follow Me/Multi-radio) ----
	{
		farm_gf_reset_states();
		// Center = Home WP (40.00000, -87.33720), radius = 0.5 mi (805 m), hyst = ~67 m
		// First fix outside (1.5 mi N: +0.0217 deg lat) -> initializes outside, no event
		CHK(farm_gf_update(1000002u, 4002170, -8733720, 0, 0, 0) == 0, "GF first fix outside initializes silently");
		// Near boundary (780m N: +0.00701 deg) -> inside hysteresis band (> 805-67=738m), must NOT flap!
		CHK(farm_gf_update(1000002u, 4000701, -8733720, 0, 0, 0) == 0, "GF hysteresis prevented boundary flap");
		// Clearly inside (0.3 mi N: +0.0043 deg = ~478 m) -> fires ARRIVED!
		CHK(farm_gf_update(1000002u, 4000430, -8733720, 0, 0, 0) == 1, "GF outside->inside fired arrival");
		farm_gf_ev_t ev;
		CHK(farm_gf_take_event(&ev) == 1 && ev.id == 1000002u && ev.arrived == 1, "GF arrival event fields exact");
		// Independent radio 1000003 starts inside -> moves outside (1.2 mi) -> fires LEFT
		CHK(farm_gf_update(1000003u, 4000080, -8733720, 0, 0, 0) == 0, "GF radio 3 init inside");
		CHK(farm_gf_update(1000003u, 4001780, -8733720, 0, 0, 0) == 1, "GF radio 3 inside->outside fired left");
		CHK(farm_gf_take_event(&ev) == 1 && ev.id == 1000003u && ev.arrived == 0, "GF leave event fields exact");

		// Follow Me mode
		farm_gf_cfg_t fm = *farm_gf_cfg();
		fm.mode = FARM_GF_MODE_FOLLOW; fm.radius_idx = 0; // 0.25mi
		farm_gf_set(&fm);
		CHK(farm_gf_update(1000002u, 4001280, -8733720, 0, 0, 0) == 0, "GF Follow Me needs own GPS");
		CHK(farm_gf_update(1000002u, 4001280, -8733720, 1, 4000000, -8733720) == 0, "GF Follow Me init outside");
		CHK(farm_gf_update(1000002u, 4000080, -8733720, 1, 4000000, -8733720) == 1, "GF Follow Me arrived near me");
	}

	// ---- TEST 4: Last-5 Breadcrumb Trail (dedup + ring wrap + movement vector) ----
	{
		farm_bc_clear();
		// Record stationary jitter (<15m) -> must dedup to 1 point
		farm_bc_record(1000002u, 4000000, -8733720, -84, 10000);
		farm_bc_record(1000002u, 4000004, -8733720, -82, 15000);
		farm_bc_pt_t pts[FARM_BC_PTS];
		CHK(farm_bc_get(1000002u, pts) == 1 && pts[0].rssi == -82, "Breadcrumbs deduped stationary fix & updated RSSI");

		// Move South-West across 5 more points (total 6 -> ring keeps newest 5)
		farm_bc_record(1000002u, 3999480, -8734060, -86, 60000);
		farm_bc_record(1000002u, 3998980, -8734560, -88, 120000);
		farm_bc_record(1000002u, 3998480, -8735060, -90, 180000);
		farm_bc_record(1000002u, 3997980, -8735560, -92, 240000);
		farm_bc_record(1000002u, 3997480, -8736060, -95, 300000);
		int n = farm_bc_get(1000002u, pts);
		CHK(n == 5 && pts[0].lat_e5 == 3997480 && pts[4].lat_e5 == 3999480, "Breadcrumbs ring buffer kept newest 5");
		int dir = -1;
		CHK(farm_bc_move_dir(1000002u, &dir) == 1 && dir == 5, "Breadcrumbs movement vector = SW (dir 5)");
	}

	// ---- TEST 5: Encrypted Distress Burst (WXD AES-256 + Wrong-Key Rejection + ACK + High Power) ----
	{
		farm_distress_tx_start(50000);
		CHK(farm_distress_tx_active() == 1, "Distress TX active");
		CHK(farm_distress_tx_tick(100) == 1, "Distress immediate first burst due");
		CHK(farm_distress_tx_tick(29000) == 0, "Distress waits 30s before repeat");
		CHK(farm_distress_tx_tick(1000) == 1, "Distress repeats at 30s");

		// Send AES-256 encrypted WXD Distress Burst
		crypt_set(PRIV_AES256, 0, 1, test_key, 1);
		dmr_farm_set_motion(0, 0xFF);
		int ok = dmr_send_distress(446000000u, 0, 1000002u, 0, 1, 3998280, -8734860);
		CHK(ok == 1 && last_dmr_tx_power == 2, "WXD Distress forced HIGH TX power (2)");

		// Wrong AES key MUST reject WXD silently!
		crypt_set(PRIV_AES256, 0, 1, wrong_key, 1);
		uint32_t seq_bad = dmr_farm_ev.seq;
		// Save bd/bt before first ota_deliver
		uint8_t sbd2[48][12], sbt2[48]; int snb2 = nb;
		memcpy(sbd2, bd, sizeof sbd2); memcpy(sbt2, bt, sizeof sbt2);
		ota_deliver(1000001u, -80);
		CHK(dmr_farm_ev.seq == seq_bad, "WXD wrong AES-256 key rejected cleanly");

		// Correct AES key accepts & decrypts WXD + updates GPS position!
		crypt_set(PRIV_AES256, 0, 1, test_key, 1);
		nb = snb2; memcpy(bd, sbd2, sizeof bd); memcpy(bt, sbt2, sizeof bt);
		ota_deliver(1000001u, -80);
		CHK(dmr_farm_ev.seq == seq_bad + 1 && dmr_farm_ev.kind == 'D' && dmr_farm_ev.param == 1, "WXD AES-256 decrypted & authenticated");
		CHK(dmr_pos_of(1000002u) && dmr_pos_of(1000002u)->lat_e5 == 3998280, "WXD updated sender GPS fix");

		// Receiver sends WXD ACK -> stops sender Distress!
		ok = dmr_send_distress(446000000u, 1, 1000001u, 1, 1, 4000000, -8733720);
		CHK(ok == 1, "WXD ACK TX succeeded");
		ota_deliver(1000002u, -81);
		CHK(dmr_farm_ev.kind == 'd', "Sender received WXD ACK");
		farm_distress_tx_acked(dmr_farm_ev.from);
		CHK(farm_distress_tx_active() == 0, "Distress TX stopped upon ACK");
	}

	// ---- TEST 6: Over-the-Air Waypoint Sharing (WXP Encrypted + Silent Auto-ACK) ----
	{
		sim_ticks += 5000u * TICK_MS;
		crypt_set(PRIV_AES256, 0, 1, test_key, 1);
		int ok = dmr_send_waypoint(446000000u, 1, 1000002u, 1000001u, 4, 4002403, -8731181);
		CHK(ok == 1, "WXP Send Pin TX succeeded");
		ota_deliver(1000002u, -83);
		CHK(dmr_farm_ev.kind == 'W' && dmr_farm_ev.code == 4 && dmr_farm_ev.lat_e5 == 4002403 && dmr_farm_ev.lon_e5 == -8731181,
		    "WXP received & decrypted Fence pin");
		sim_ticks += 200u * TICK_MS;
		int ack_ok = dmr_farm_reply_poll(446000000u, 1, 1, 0, 0, 0);
		CHK(ack_ok == 1, "WXP silent auto-ACK sent");
		ota_deliver(1000001u, -84);
		CHK(dmr_farm_ev.kind == 'w' && dmr_farm_ev.code == 4, "Sender received WXP pin ACK");
	}

	// ---- TEST 7: Offline GPS Daylight (the test origin IL, Dec 28 2026, CST = UTC-6) ----
	{
		farm_daylight_t dl;
		// 40.00000 N, -87.33720 W, 2026-12-28 22:00 UTC = 16:00 CST
		int ok = farm_daylight_calc(2026, 12, 28, 22, 0, -360, 4000000, -8733720, &dl);
		CHK(ok == 1 && dl.valid == 1, "Daylight calc succeeded for the test origin IL");
		// the test origin IL Dec 28: Sunrise ~07:10-07:20 CST, Sunset ~16:25-16:40 CST, Last Light ~16:55-17:10 CST
		CHK(dl.rise_h == 7 && dl.rise_m >= 5 && dl.rise_m <= 25, "the test origin Dec 28 sunrise ~07:15 CST");
		CHK(dl.set_h == 16 && dl.set_m >= 20 && dl.set_m <= 45, "the test origin Dec 28 sunset ~16:33 CST");
		CHK(dl.dusk_h == 16 || dl.dusk_h == 17, "the test origin Dec 28 civil twilight ~17:04 CST");
		CHK(dl.is_night == 0 && dl.min_to_set > 0 && dl.min_to_dusk > dl.min_to_set, "16:00 CST is daytime before sunset");
		// Check 18:00 CST (00:00 UTC next day) -> night!
		ok = farm_daylight_calc(2026, 12, 29, 0, 0, -360, 4000000, -8733720, &dl);
		CHK(ok == 1 && dl.is_night == 1, "18:00 CST is night");
	}

	// ---- TEST 8: Speed & Heading Formatting ----
	{
		char b1[20], b2[20];
		CHK(farm_gps_mph(547) == 34, "54.7 km/h -> 34 mph");
		CHK(farm_gps_hdg16(1800, 1) == 8, "180.0 deg -> S (8)");
		farm_motion_fmt(b1, 34, 8);
		farm_motion_fmt(b2, 1, 8);
		CHK(strcmp(b1, "34mph S") == 0, "Motion fmt moving = 34mph S");
		CHK(strcmp(b2, "Stopped") == 0, "Motion fmt <2mph = Stopped");
	}

	// ---- TEST 9: Solo Auto-Echo Mode (500ms delay + peak RSSI + OTA WXL cmd=3) ----
	{
		farm_echo_set(1);
		CHK(farm_echo_is_on() == 1, "Echo armed");
		farm_echo_note_rx(1000002u, -86);
		farm_echo_note_rx(1000002u, -78);	// peak
		farm_echo_note_rx(1000002u, -84);
		farm_echo_on_call_end();
		uint32_t edst = 0; int8_t erssi = 0;
		CHK(farm_echo_tick(300, &edst, &erssi) == 0, "Echo waits 500ms after carrier drop");
		CHK(farm_echo_tick(250, &edst, &erssi) == 1 && edst == 1000002u && erssi == -78, "Echo fires at 500ms with peak -78 dBm");
		CHK(dmr_send_echo_reply(446000000u, 1, edst, 1000001u, erssi) == 1, "Echo WXL cmd=3 TX succeeded");
		ota_deliver(1000002u, -80);
		CHK(dmr_farm_ev.kind == 'E' && dmr_farm_ev.param == -78, "Field radio received Echo -78 dBm");
	}

	// ---- TEST 10: Auto-Sunset Night Mode ----
	{
		farm_night_set_mode(FARM_NIGHT_OFF);
		CHK(farm_night_is_active() == 0, "Night Mode Off");
		farm_night_set_mode(FARM_NIGHT_ON);
		CHK(farm_night_is_active() == 1, "Night Mode Forced On");
		farm_night_set_mode(FARM_NIGHT_AUTO);
		farm_night_update_solar(0);
		CHK(farm_night_is_active() == 0, "Night Mode Auto -> Day = inactive");
		CHK(farm_night_update_solar(1) == 1 && farm_night_is_active() == 1, "Night Mode Auto -> Sunset = active");
	}

	// ---- TEST 11: Missed Activity Log (8-entry ring buffer, newest-first) ----
	{
		farm_act_clear();
		for (int i = 0; i < 10; i++) {
			farm_act_add(1000100u + (uint32_t)i, (uint8_t)((i % 8) + 1), -95 + i, 1000u * (uint32_t)i, 1, (uint16_t)(10 + i), (uint8_t)(i & 7));
		}
		CHK(farm_act_count() == FARM_ACT_N, "Activity log capped at 8 entries");
		CHK(farm_act_get(0)->id == 1000109u && farm_act_get(7)->id == 1000102u, "Activity log newest-first ring wrap exact");
	}

	printf("test_j13: %d passed, %d failed\n", pass_cnt, fail_cnt);
	return fail_cnt ? 1 : 0;
}
