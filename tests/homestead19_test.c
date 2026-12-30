// SPDX-License-Identifier: GPL-3.0-or-later
// Host unit tests for 1.8-homestead19:
// FCV5->FCV6 migration, Smart Relay Pick & Reach, Directed WXM & Retry/Backoff,
// Parked Relay + Base Mode, Base VHF<->UHF Bridge, Base NOAA 1050Hz WAT Goertzel Watch,
// Base Offline Fallback, Rally Recall (WXV), Stun/Wipe/Untrust (WXZ) & Panic Zeroize.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "farm.h"
#include "crypt.h"
#include "geo.h"
#include "fmath.h"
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

static int checks = 0, failed = 0;
#define CHECK(cond, msg) do { checks++; if (!(cond)) { fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); failed++; } else { printf("ok   %s\n", msg); } } while (0)

int main(void)
{
	static const uint8_t test_key[32] = {
		0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x01,
		0x23,0x45,0x67,0x89,0xAB,0xCD,0xEF,0x10,0x32,0x54,0x76,0x98,0xBA,0xDC,0xFE,0x09
	};
	memset(fake_flash, 0xFF, sizeof fake_flash);
	memset(&saved, 0, sizeof saved);
	crypt_set(PRIV_AES256, 0, 1, test_key, 1);

	// 1. FCV5 -> FCV6 migration preserves homestead18 keyring, waypoints, mesh, vrelay
	{
		farm_store_v5_t v5;
		memset(&v5, 0, sizeof v5);
		v5.magic = 0x46435635u;
		v5.seq = 42;
		v5.wp[0].valid = 1; v5.wp[0].lat_e5 = 4070880; v5.wp[0].lon_e5 = -7400600;
		v5.wp[1].valid = 1; v5.wp[1].lat_e5 = 4071280; v5.wp[1].lon_e5 = -7400600;
		v5.fleet_guard_on = 1;
		v5.mesh_on = 1; v5.mesh_hop_limit = 4; v5.voice_relay_on = 1;
		v5.key_active_slot = 0; v5.key_prev_slot = 0xFF;
		v5.key_slots[0].used = 1; v5.key_slots[0].key_id = 1;
		memcpy(v5.key_slots[0].key, test_key, 32);
		v5.crc = crc32_local(&v5, (uint32_t)(sizeof v5 - sizeof v5.crc));
		memcpy(fake_flash, &v5, sizeof v5);

		farm_cov_reset_cache();
		farm_cov_init();
		CHECK(farm_mesh_is_on() == 1 && farm_mesh_get_hops() == 4, "FCV5->FCV6 preserves mesh settings");
		CHECK(farm_vrelay_is_on() == 1, "FCV5->FCV6 preserves voice relay");
		CHECK(farm_wp_get(0)->valid == 1 && farm_wp_get(0)->lat_e5 == 4070880, "FCV5->FCV6 preserves waypoints");
		CHECK(farm_parked_get_mode() == FARM_PARK_ASK && farm_parked_get_tx_pwr() == 1, "FCV6 defaults Ask & Mid pwr");
		CHECK(farm_bridge_is_on() == 0 && farm_bridge_vhf_idx() == 0 && farm_bridge_uhf_idx() == 2, "FCV6 defaults Bridge Off VH1<->UH1");
		CHECK(farm_wx_is_on() == 0 && farm_wx_ch_idx() == 6 && farm_wx_iv_min() == 5, "FCV6 defaults WX Watch Off 162.550 5m");
		// Save as FCV6 and reload
		farm_parked_set_tx_pwr(2);
		farm_cov_reset_cache();
		farm_cov_init();
		CHECK(farm_parked_get_tx_pwr() == 2, "FCV6 persists and reloads cleanly");
		farm_parked_set_tx_pwr(1);
		farm_mesh_set_on(0);
		farm_vrelay_set_on(0);
	}

	// 2. Smart Relay Pick + Neighbor Table + Reach + Base Offline Fallback
	{
		farm_nbr_reset();
		farm_rel_reset();
		uint32_t t = 100000u;
		uint32_t r1 = 1000001u, r2 = 1000002u, r3 = 1000003u, r4 = 1000004u, r5 = 1000005u;
		// R2 hears R5 at -88, we hear R2 at -90 -> bottleneck -90
		// R3 hears R5 at -80, we hear R3 at -98 -> bottleneck -98
		// R4 hears R5 at -75, we hear R4 at -75 -> BUT R4 battery is 15% (<20%, must skip!)
		int8_t p2[5] = { -90, 0, -95, -92, -88 };
		int8_t p3[5] = { -98, -95, 0, -90, -80 };
		int8_t p4[5] = { -75, -80, -85, 0, -75 };
		farm_nbr_note_rx(r2, -90, 80, 0, t); farm_nbr_note_report(r2, 80, 0, p2, t);
		farm_nbr_note_rx(r3, -98, 90, 0, t); farm_nbr_note_report(r3, 90, 0, p3, t);
		farm_nbr_note_rx(r4, -75, 15, 0, t); farm_nbr_note_report(r4, 15, 0, p4, t);

		int8_t lr = 0;
		uint32_t pick = farm_nbr_pick_relay(r1, r5, t + 1000u, &lr);
		CHECK(pick == r2 && lr == -90, "Smart Relay Pick chooses highest min-of-links and skips <20% batt");

		// If R3 becomes Parked Relay (+8 dB bonus): -98+8 = -90 (tie, R2 checked first), make R3 -96 -> -96+8 = -88 > -90
		farm_nbr_note_rx(r3, -96, 90, 1, t); farm_nbr_note_report(r3, 90, 1, p3, t);
		pick = farm_nbr_pick_relay(r1, r5, t + 1000u, &lr);
		CHECK(pick == r3 && lr == -96, "Smart Relay Pick prefers Parked Relay (+8 dB bonus)");

		// If R3 becomes Base Relay (+14 dB bonus), even at -102 it beats R2 (-90): -102+14 = -88 > -90
		farm_nbr_note_rx(r3, -102, 100, 2, t); farm_nbr_note_report(r3, 100, 2, p3, t);
		pick = farm_nbr_pick_relay(r1, r5, t + 1000u, &lr);
		CHECK(pick == r3 && lr == -102, "Smart Relay Pick strongly prefers Base Relay (+14 dB bonus)");

		// Base Offline Fallback: after >10 min without hearing R3 (Base), refresh R2 only -> silently falls back to R2
		uint32_t t_late = t + FARM_NBR_STALE_MS + 5000u;
		farm_nbr_note_rx(r2, -90, 80, 0, t_late - 1000u);
		farm_nbr_note_report(r2, 80, 0, p2, t_late - 1000u);
		pick = farm_nbr_pick_relay(r1, r5, t_late, &lr);
		CHECK(pick == r2 && lr == -90, "Base offline (>10 min) silently falls back to peer relay R2");
		CHECK(farm_nbr_active_parked_relay(t_late) == 0, "Stale Base is no longer reported as active relay");

		// Reach screen for R5 shows Via R2
		farm_reach_t rc;
		farm_nbr_reach(r1, 4, t_late, &rc);
		CHECK(rc.kind == FARM_REACH_VIA && rc.via_slot == 1 && rc.rssi_dbm == -90, "Reach shows R5 Via R2 (-90)");

		// Directed retry + backoff + NOT DELIVERED
		uint8_t dummy[8] = { 'W','X','S',1,1,0,0,0 };
		farm_rel_start(r5, 0x12345678u, 0, dummy, 8, t_late);
		farm_mesh_tx_t tx;
		CHECK(farm_rel_tick(9000u, r1, t_late + 9000u, &tx) == 0, "No retry before 10s");
		CHECK(farm_rel_tick(1500u, r1, t_late + 10500u, &tx) == 1 && tx.relay_id == r2, "Try 1 at 10s uses directed relay R2");
		CHECK(farm_rel_tick(15000u, r1, t_late + 25500u, &tx) == 1 && tx.relay_id == r2, "Try 2 after 15s backoff uses R2");
		CHECK(farm_rel_tick(20000u, r1, t_late + 45500u, &tx) == 1 && tx.relay_id == 0, "Try 3 after 20s falls back to managed flood");
		CHECK(farm_rel_tick(15000u, r1, t_late + 60500u, &tx) == 0, "No try 4");
		farm_rel_status_t rs; farm_rel_status(&rs);
		CHECK(rs.state == FARM_REL_FAILED, "Exhausted retries show NOT DELIVERED");

		// Delivery receipt with via_slot
		farm_rel_start(r5, 0xAABBCCDDu, 0, dummy, 8, t_late);
		CHECK(farm_mesh_on_receipt_ex(r5, 0xAABBCCDDu, 2, -90) == 1, "Delivery receipt matches tracked msg");
		farm_rel_status(&rs);
		CHECK(rs.state == FARM_REL_DELIVERED && rs.via_slot == 2 && rs.via_rssi == -90, "Receipt records delivered via R2 (-90)");
	}

	// 3. Parked Relay + Base Mode
	{
		farm_mesh_set_on(0);
		farm_vrelay_set_on(0);
		farm_parked_set_mode(FARM_PARK_ASK);
		farm_parked_reset();
		// Infer external power from steady >= 8200 mV over 30 s
		farm_parked_note_batt(8280, 0, 1000u);
		farm_parked_note_batt(8285, 0, 20000u);
		farm_parked_note_batt(8280, 0, 40000u);
		CHECK(farm_parked_state()->ext_pwr == 1, "Parked Relay infers ext power from steady 8.28V idle");
		// Stationary <20 m for 2 min triggers Ask prompt
		int bcn = 0, soff = 0;
		farm_parked_tick(1000u, 1, 4071280, -7400600, 0, &bcn, &soff);
		farm_parked_tick(120000u, 1, 4071281, -7400600, 0, &bcn, &soff);
		CHECK(farm_parked_is_prompting() == 1, "Ask mode enters 10s prompt when stationary & ext power");
		// Auto-accept after 10 s
		farm_parked_tick(10000u, 1, 4071281, -7400600, 0, &bcn, &soff);
		CHECK(farm_parked_is_active() == 1 && bcn == 1 && soff == 1, "Prompt auto-accepts after 10s, requests beacon & screen off");
		CHECK(farm_mesh_is_on() == 1 && farm_vrelay_is_on() == 1, "Parked Relay enables Mesh & Voice Relay");
		CHECK(farm_parked_relay_power(0) == 2, "Parked Relay steps relayed TX up to High (2)");
		// Thermal/duty guard drops High -> Mid
		farm_parked_note_relay_tx(26000u);
		CHECK(farm_parked_relay_power(0) == 1, "Thermal/duty guard drops Parked Relay TX to Mid (1)");
		// Moving >= 5 mph releases and restores exact prior settings (Off / Off)
		farm_parked_tick(1000u, 1, 4071281, -7400600, 7, &bcn, &soff);
		CHECK(farm_parked_is_active() == 0 && bcn == 1, "Movement >= 5 mph releases Parked Relay");
		CHECK(farm_mesh_is_on() == 0 && farm_vrelay_is_on() == 0, "Parked Relay restores exact prior Mesh & Voice Relay");

		// Manual Relay Post toggle works without ext power
		farm_parked_note_batt(7600, 0, 50000u);
		CHECK(farm_parked_state()->ext_pwr == 0, "Low batt voltage clears ext_pwr");
		CHECK(farm_parked_manual_toggle(1, 8, 0, &bcn) == -1, "Manual Relay Post warns when moving >= 5 mph");
		CHECK(farm_parked_manual_toggle(1, 8, 1, &bcn) == 1 && farm_parked_is_active() == 1, "Manual Relay Post activates with override");
		farm_parked_exit(&bcn);
		CHECK(farm_parked_is_active() == 0 && farm_mesh_is_on() == 0, "Manual exit restores settings");

		// Base Mode: NO GPS, NO ext power, persists across reboot, never auto-releases, configurable TX power
		farm_parked_set_tx_pwr(1); // Mid default
		farm_parked_set_mode(FARM_PARK_BASE);
		CHECK(farm_parked_is_base() == 1 && farm_parked_role_code() == 2, "Base mode activates immediately without GPS/ext power");
		CHECK(farm_parked_is_locked() == 0, "Base mode keeps dim status screen (not hard-off)");
		CHECK(farm_parked_relay_power(0) == 1, "Base mode uses configured Mid relayed TX power");
		farm_parked_note_relay_tx(26000u);
		CHECK(farm_parked_relay_power(0) == 0, "Base mode duty guard steps Mid down to Low");
		// Movement & unplug must NOT release Base mode
		farm_parked_note_batt(7500, 0, 60000u);
		farm_parked_tick(1000u, 1, 4074480, -7403800, 25, &bcn, &soff);
		CHECK(farm_parked_is_base() == 1, "Base mode never auto-releases on movement or unplug");
		// Simulate reboot: reset RAM cache & parked state, tick with no GPS
		farm_cov_reset_cache();
		farm_parked_reset();
		farm_parked_tick(500u, 0, 0, 0, 0, &bcn, &soff);
		CHECK(farm_parked_is_base() == 1 && farm_mesh_is_on() == 1 && farm_vrelay_is_on() == 1, "Base mode persists across reboot with no GPS");
		// Manual hold-Back + confirm exits Base mode
		farm_parked_base_exit_request();
		CHECK(farm_parked_state()->exit_confirm == 1, "Base exit requests confirmation");
		farm_parked_base_exit_confirm(1, &bcn);
		CHECK(farm_parked_is_base() == 0 && farm_parked_get_mode() == FARM_PARK_ASK && bcn == 1, "Confirmed Base exit returns to Ask & beacons");
	}

	// 4. Base VHF<->UHF Farm Bridge (dwell, pause/hang, dedupe no ping-pong, EMCON)
	{
		farm_parked_set_mode(FARM_PARK_BASE);
		farm_bridge_reset();
		farm_bridge_set(1, 0, 2); // VH1 <-> UH1
		uint8_t ch = 99;
		CHECK(farm_bridge_tick(1000u, 1, &ch) == 0, "Bridge pauses dwell while busy");
		CHECK(farm_bridge_tick(1000u, 0, &ch) == 0, "Bridge respects 1500ms hang timer after busy");
		CHECK(farm_bridge_tick(2500u, 0, &ch) == 1 && ch == 2, "Bridge alternates to UHF1 after hang + dwell");
		CHECK(farm_bridge_tick(1500u, 0, &ch) == 1 && ch == 0, "Bridge alternates back to VHF1");

		uint8_t pkt[10] = { 'W','X','S',1,2,0,0,0,0,0 };
		CHECK(farm_bridge_enqueue_data(1000002u, 0xFFFFFFu, 1, 0x9988u, 0, 0, pkt, 10, 0) == 1, "Bridge queues VHF1 data for UHF1");
		CHECK(farm_bridge_enqueue_data(1000002u, 0xFFFFFFu, 1, 0x9988u, 0, 0, pkt, 10, 2) == 0, "Bridge dedupe prevents UHF1->VHF1 ping-pong");
		uint8_t tch = 99; farm_mesh_tx_t btx;
		CHECK(farm_bridge_pop_data(&tch, &btx) == 1 && tch == 2 && btx.msg_id == 0x9988u, "Bridge pops job targeting UHF1");
		CHECK(farm_bridge_vrelay_target_ch(0) == 2 && farm_bridge_vrelay_target_ch(2) == 0, "Voice Relay bridge targets opposite band");

		// EMCON: blocks normal bridge, allows Distress
		farm_emcon_set(1);
		CHECK(farm_bridge_enqueue_data(1000002u, 0xFFFFFFu, 1, 0x7777u, 0, 0, pkt, 10, 0) == 0, "Bridge blocks normal traffic in EMCON");
		CHECK(farm_bridge_enqueue_data(1000002u, 0xFFFFFFu, 1, 0x7778u, 1, 0, pkt, 10, 0) == 1, "Bridge allows Distress in EMCON");
		farm_emcon_set(0);
	}

	// 5. Base NOAA 1050 Hz Weather Alert Watch (Goertzel + 3s confirm + 15m rate limit)
	{
		farm_wx_reset();
		farm_wx_set(1, 6, 5); // 162.550 MHz, every 5 min
		int16_t buf[160]; // 20 ms at 8000 Hz
		// Pure 1050 Hz sine wave
		for (int i = 0; i < 160; i++) buf[i] = (int16_t)(12000.0 * sin(2.0 * 3.14159265 * 1050.0 * i / 8000.0));
		CHECK(farm_wx_goertzel_detect(buf, 160, 8000) == 1, "Goertzel detects pure 1050 Hz WAT tone");

		// Off-frequency 800 Hz tone
		for (int i = 0; i < 160; i++) buf[i] = (int16_t)(12000.0 * sin(2.0 * 3.14159265 * 800.0 * i / 8000.0));
		CHECK(farm_wx_goertzel_detect(buf, 160, 8000) == 0, "Goertzel rejects 800 Hz tone");

		// Off-frequency 1500 Hz tone
		for (int i = 0; i < 160; i++) buf[i] = (int16_t)(12000.0 * sin(2.0 * 3.14159265 * 1500.0 * i / 8000.0));
		CHECK(farm_wx_goertzel_detect(buf, 160, 8000) == 0, "Goertzel rejects 1500 Hz tone");

		// Synthetic broadband noise / voice-like mix
		uint32_t rng = 0x12345678u;
		for (int i = 0; i < 160; i++) {
			rng = rng * 1664525u + 1013904223u;
			double v = 5000.0 * sin(2.0 * 3.14159265 * 450.0 * i / 8000.0)
			         + 4000.0 * sin(2.0 * 3.14159265 * 1850.0 * i / 8000.0)
			         + (int16_t)(rng >> 18);
			buf[i] = (int16_t)v;
		}
		CHECK(farm_wx_goertzel_detect(buf, 160, 8000) == 0, "Goertzel rejects voice/noise mix");

		// Silence
		memset(buf, 0, sizeof buf);
		CHECK(farm_wx_goertzel_detect(buf, 160, 8000) == 0, "Goertzel rejects silence");

		// Sustained 3000 ms (150 blocks of 20 ms) triggers alert; 15 min rate limit blocks 5 min later, allows 16 min later
		for (int i = 0; i < 160; i++) buf[i] = (int16_t)(12000.0 * sin(2.0 * 3.14159265 * 1050.0 * i / 8000.0));
		int fired = 0;
		for (int b = 0; b < 149; b++) fired |= farm_wx_feed_pcm(buf, 160, 8000, 100000u + (uint32_t)b * 20u);
		CHECK(fired == 0, "WX Watch does not trigger before 3.0 s sustained 1050 Hz");
		fired = farm_wx_feed_pcm(buf, 160, 8000, 103000u);
		CHECK(fired == 1, "WX Watch triggers at 3.0 s sustained 1050 Hz");

		// 5 min later: rate-limited!
		int fired2 = 0;
		for (int b = 0; b < 155; b++) fired2 |= farm_wx_feed_pcm(buf, 160, 8000, 403000u + (uint32_t)b * 20u);
		CHECK(fired2 == 0, "WX Watch rate-limits second alert within 15 min");

		// 16 min later: allowed again!
		int fired3 = 0;
		for (int b = 0; b < 155; b++) fired3 |= farm_wx_feed_pcm(buf, 160, 8000, 1063000u + (uint32_t)b * 20u);
		CHECK(fired3 == 1, "WX Watch allows alert after 15 min rate limit expires");

		// Receiver alert dedupe
		CHECK(farm_wx_on_alert(1000001u, 1, 6) == 1, "Receiver accepts WXE alert");
		CHECK(farm_wx_on_alert(1000001u, 1, 6) == 0, "Receiver deduplicates WXE repeat");
		uint32_t wf = 0; uint8_t wc = 0;
		CHECK(farm_wx_take_rx_alert(&wf, &wc) == 1 && wf == 1000001u && wc == 6, "Receiver surfaces NOAA WX ALERT");

		// Exit base mode cleanly
		int bcn = 0;
		farm_parked_base_exit_confirm(1, &bcn);
	}

	// 6. Rally Recall (WXV): sender board, countdown, receiver nav/Moving/Arrived, Stand Down
	{
		farm_rally_reset();
		farm_emcon_set(1);
		CHECK(farm_rally_start(1000001u, 1, 10, 0, 0, 5) == 0, "Rally Recall blocked in EMCON");
		farm_emcon_set(0);
		CHECK(farm_rally_start(1000001u, 1, 10, 0, 0, 5) == 1, "Rally Recall starts from saved WP 1 (Bin) with 10m timer");
		int tx1 = 0, mv = 0, ar = 0;
		farm_rally_tick(1200u, 0, 0, 0, 0, &tx1, &mv, &ar);
		CHECK(tx1 == 1 && farm_rally_state()->rem_ms == 10u * 60000u - 1200u, "Rally repeats TX & ticks countdown");
		farm_rally_on_status(1000002u, 5, FARM_RALLY_ACK);
		farm_rally_on_status(1000002u, 5, FARM_RALLY_MOVING);
		farm_rally_on_status(1000003u, 5, FARM_RALLY_ARRIVED);
		CHECK(farm_rally_state()->board[1] == FARM_RALLY_MOVING && farm_rally_state()->board[2] == FARM_RALLY_ARRIVED, "Sender board tracks R1-R5 ACK/MOV/ARR");

		// Receiver side
		farm_rally_reset();
		int wack = 0;
		CHECK(farm_rally_on_cmd(1000001u, 7, 1, 5, 4071280, -7400600, &wack) == 1 && wack == 1, "Receiver accepts Rally & wants ACK");
		CHECK(farm_rally_on_cmd(1000001u, 7, 1, 5, 4071280, -7400600, &wack) == 0, "Receiver ignores duplicate Rally repeat");
		// Moving toward rally
		farm_rally_tick(1000u, 1, 4070880, -7400600, 5, &tx1, &mv, &ar);
		CHECK(mv == 1 && ar == 0, "Receiver triggers Moving status");
		// Arrived within 30 m
		farm_rally_tick(1000u, 1, 4071280, -7400600, 0, &tx1, &mv, &ar);
		CHECK(ar == 1, "Receiver triggers Arrived status within 30 m");
		// Stand Down
		farm_rally_on_stand_down(1000001u, 7);
		CHECK(farm_rally_state()->active == 0, "Stand Down clears active Rally");
	}

	// 7. Lost-Radio Stun / Wipe / Untrust (WXZ) + Anti-Replay + Local Wipe
	{
		farm_sec_reset();
		crypt_set(PRIV_AES256, 0, 1, test_key, 1);
		uint32_t ctr = 0; uint8_t mac4[4];
		// Homestead: no radio is the commander until the owner marks one; remote commands are refused until a commander is chosen
		CHECK(!farm_sec_is_commander() && farm_sec_get_commander_id() == 0, "Default: not commander, no commander chosen");
		CHECK(farm_sec_prepare_tx(1000002u, 1000003u, FARM_SEC_ACT_STUN, &ctr, mac4) == 0, "Unmarked radio rejected from preparing WXZ");
		farm_sec_set_commander(1);
		farm_sec_set_commander_slot(0);	// R1 = first Private Call contact (1000001) is the commander
		CHECK(farm_sec_get_commander_id() == 1000001u, "Commander slot 0 resolves to R1");
		CHECK(farm_sec_prepare_tx(1000001u, 1000003u, FARM_SEC_ACT_STUN, &ctr, mac4) == 1 && ctr == 1, "Commander prepares authenticated STUN cmd");

		// Reject wrong sender, wrong MAC, replay
		int wack = 0, dwipe = 0;
		CHECK(farm_sec_on_cmd(1000002u, 1000003u, 1000003u, FARM_SEC_ACT_STUN, ctr, mac4, &wack, &dwipe) == 0, "Receiver rejects STUN from a radio other than the commander");
		uint8_t badmac[4] = { (uint8_t)(mac4[0] ^ 0xFF), mac4[1], mac4[2], mac4[3] };
		CHECK(farm_sec_on_cmd(1000001u, 1000003u, 1000003u, FARM_SEC_ACT_STUN, ctr, badmac, &wack, &dwipe) == 0, "Receiver rejects STUN with bad MAC");

		// Accept valid STUN
		CHECK(farm_sec_on_cmd(1000001u, 1000003u, 1000003u, FARM_SEC_ACT_STUN, ctr, mac4, &wack, &dwipe) == 1 && wack == 1 && dwipe == 0, "Receiver accepts valid STUN & wants ACK");
		CHECK(farm_sec_is_stunned() == 1, "Radio is now STUNNED");
		// Replay of same ctr rejected
		CHECK(farm_sec_on_cmd(1000001u, 1000003u, 1000003u, FARM_SEC_ACT_STUN, ctr, mac4, &wack, &dwipe) == 0, "Receiver rejects replayed STUN counter");
		// Stun persists across simulated reboot
		farm_cov_reset_cache();
		farm_cov_init();
		CHECK(farm_sec_is_stunned() == 1, "STUN lock persists across reboot");
		// Custom hashed PIN unlock
		farm_sec_set_pin("4829");
		CHECK(farm_sec_unlock_pin("1234") == 0 && farm_sec_is_stunned() == 1, "Wrong PIN keeps radio STUNNED");
		CHECK(farm_sec_unlock_pin("4829") == 1 && farm_sec_is_stunned() == 0, "Correct custom hashed PIN unlocks radio");

		// Untrust & Retrust
		uint32_t ctr2 = 0; uint8_t mac2[4];
		CHECK(farm_sec_prepare_tx(1000001u, 1000004u, FARM_SEC_ACT_UNTRUST, &ctr2, mac2) == 1 && ctr2 == 2, "Commander prepares UNTRUST for R4");
		CHECK(farm_sec_on_cmd(1000001u, 1000003u, 1000004u, FARM_SEC_ACT_UNTRUST, ctr2, mac2, &wack, &dwipe) == 1, "Fleet accepts UNTRUST R4");
		CHECK(farm_fleet_is_trusted(1000004u) == 0, "R4 is now untrusted");
		CHECK(farm_guard_allow_data(1000004u, 1, 9999u, 1, -80, 5000u) == 0, "Fleet Guard rejects data from untrusted R4");
		uint32_t ctr3 = 0; uint8_t mac3[4];
		CHECK(farm_sec_prepare_tx(1000001u, 1000004u, FARM_SEC_ACT_RETRUST, &ctr3, mac3) == 1 && ctr3 == 3, "Commander prepares RETRUST for R4");
		CHECK(farm_sec_on_cmd(1000001u, 1000003u, 1000004u, FARM_SEC_ACT_RETRUST, ctr3, mac3, &wack, &dwipe) == 1, "Fleet accepts RETRUST R4");
		CHECK(farm_fleet_is_trusted(1000004u) == 1, "R4 is trusted again");

		// Wipe zeroizes ONLY intended regions (FCV6 keyring/staged/wp/cov + saved.x[67..99] + crypt RAM)
		memset(saved.x, 0xAA, sizeof saved.x);
		saved.x[67] = 1;
		memcpy(&saved.x[68], test_key, 32);
		uint32_t ctr4 = 0; uint8_t mac4w[4];
		CHECK(farm_sec_prepare_tx(1000001u, 1000003u, FARM_SEC_ACT_WIPE, &ctr4, mac4w) == 1 && ctr4 == 4, "Commander prepares WIPE for R3");
		CHECK(farm_sec_on_cmd(1000001u, 1000003u, 1000003u, FARM_SEC_ACT_WIPE, ctr4, mac4w, &wack, &dwipe) == 1 && dwipe == 1, "Target accepts WIPE & requests ACK+wipe");
		farm_sec_wipe_execute(saved.x);
		int kzero = 1;
		for (int i = 67; i < 100; i++) if (saved.x[i] != 0) kzero = 0;
		CHECK(kzero == 1, "Wipe zeroizes saved.x[67..99] completely");
		CHECK(saved.x[66] == 0xAA && saved.x[100] == 0xAA, "Wipe leaves non-key saved.x regions intact");
		CHECK(farm_wp_get(0)->valid == 0 && farm_cov_total_samples() == 0, "Wipe zeroizes waypoints & coverage");
		CHECK(crypt_type() == PRIV_OFF, "Wipe zeroizes crypt RAM keys");
		CHECK(farm_sec_take_wipe_reboot() == 1, "Wipe flags clean reboot");
	}

	printf("homestead19_test: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
