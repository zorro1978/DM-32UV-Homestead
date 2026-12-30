// SPDX-License-Identifier: GPL-3.0-or-later
// Host unit tests for 1.8-homestead18: FCV5 migration, Farm Mesh, Voice Relay, Fleet Go Dark, Key Rotation & OTA Rekey
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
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
static uint32_t fake_ticks = 10000u;
uint32_t board_ticks(void) { fake_ticks += 137u; return fake_ticks; }
uint32_t settings_seq(void) { return 7u; }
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
	static const uint8_t k0[32] = {
		0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88, 0x99,0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x01,
		0x23,0x45,0x67,0x89,0xAB,0xCD,0xEF,0x10, 0x32,0x54,0x76,0x98,0xBA,0xDC,0xFE,0x02
	};
	static const uint8_t k1[32] = {
		0xA1,0xB2,0xC3,0xD4,0xE5,0xF6,0x07,0x18, 0x29,0x3A,0x4B,0x5C,0x6D,0x7E,0x8F,0x90,
		0x01,0x12,0x23,0x34,0x45,0x56,0x67,0x78, 0x89,0x9A,0xAB,0xBC,0xCD,0xDE,0xEF,0xF1
	};

	// =========================================================================
	// 1. FCV4 -> FCV5 store migration (preserves all v4 fields, new fields Off)
	// =========================================================================
	{
		memset(fake_flash, 0xFF, sizeof fake_flash);
		farm_store_v4_t v4;
		memset(&v4, 0, sizeof v4);
		v4.magic = 0x46435634u;	// "FCV4"
		v4.seq = 42;
		v4.b[2][1].count = 15; v4.b[2][1].rssi_sum = -1200; v4.b[2][1].max_mi10 = 35;
		v4.gf.enabled = 1; v4.gf.radius_idx = 2; v4.gf.trigger = 1; v4.gf.lat_e5 = 4071180; v4.gf.lon_e5 = -7400600;
		v4.wp[0].valid = 1; v4.wp[0].lat_e5 = 4071180; v4.wp[0].lon_e5 = -7400600;
		v4.link_anchor_id = 1000002u;
		v4.night_mode = 2;
		v4.batt_stepdown_on = 0;
		v4.fleet_guard_on = 1;
		v4.rfi_watch_on = 1;
		v4.homing_iv_sec = 60;
		v4.rfi_thresh_dbm = -95;
		v4.speed_limit_mph = 25;
		v4.rot_period_min = 15;
		v4.speed_parent_id = 1000001u;
		v4.duress_pin_set = 1;
		memcpy(v4.duress_pin, "4321", 4);
		v4.crc = crc32_local(&v4, (uint32_t)(sizeof v4 - sizeof v4.crc));
		memcpy(fake_flash, &v4, sizeof v4);

		farm_cov_reset_cache();
		farm_cov_init();
		CHECK(farm_cov_bucket(2, 1)->count == 15 && farm_cov_bucket(2, 1)->max_mi10 == 35, "FCV5 migration preserves coverage buckets");
		CHECK(farm_gf_cfg()->enabled == 1 && farm_gf_cfg()->radius_idx == 2, "FCV5 migration preserves geofence");
		CHECK(farm_wp_get(0)->valid == 1 && farm_wp_get(0)->lat_e5 == 4071180, "FCV5 migration preserves waypoints");
		CHECK(farm_link_anchor_get() == 1000002u && farm_night_get_mode() == 2, "FCV5 migration preserves anchor & night mode");
		CHECK(farm_rfi_get_thresh() == -95 && farm_speed_get_limit() == 25 && farm_rot_get_period() == 15, "FCV5 migration preserves homestead17 settings");
		CHECK(farm_duress_pin_is_set() && farm_duress_pin_check("4321"), "FCV5 migration preserves duress PIN");
		CHECK(farm_mesh_is_on() == 0 && farm_mesh_get_hops() == 3, "FCV5 migration defaults Mesh Off, hops=3");
		CHECK(farm_vrelay_is_on() == 0, "FCV5 migration defaults Voice Relay Off");
		uint8_t don = 1, ds = 0, de = 0;
		farm_dark_sched_get(&don, &ds, &de);
		CHECK(don == 0 && ds == 21 && de == 5, "FCV5 migration defaults Dark Window Off (21-05)");
		CHECK(farm_key_rot_get() == 0, "FCV5 migration defaults Key Rotation Off");

		// Persist FCV5 and reload
		farm_mesh_set_on(1); farm_mesh_set_hops(4); farm_vrelay_set_on(1);
		farm_cov_reset_cache();
		farm_cov_init();
		CHECK(farm_mesh_is_on() == 1 && farm_mesh_get_hops() == 4 && farm_vrelay_is_on() == 1, "FCV5 save & reload persists homestead18 settings");
		farm_mesh_set_on(0); farm_mesh_set_hops(3); farm_vrelay_set_on(0);
	}

	// =========================================================================
	// 2. Farm Mesh: dedupe, managed flooding, backoff, hop limit, EMCON, receipts
	// =========================================================================
	{
		farm_mesh_reset();
		farm_emcon_set(0);
		farm_mesh_set_on(1);
		CHECK(farm_mesh_seen_or_add(1000001u, 100u) == 0, "Mesh dedup accepts fresh (src,id)");
		CHECK(farm_mesh_seen_or_add(1000001u, 100u) == 1, "Mesh dedup rejects duplicate (src,id)");
		// Fill 32 more entries to wrap ring
		for (uint32_t i = 1; i <= 32; i++) CHECK(farm_mesh_seen_or_add(1000001u, 200u + i) == 0, "Mesh dedup ring accepts unique ID");
		CHECK(farm_mesh_seen_or_add(1000001u, 100u) == 0, "Mesh dedup 32-entry ring evicts oldest");

		uint8_t dummy[14] = "WXQ1234567890";
		CHECK(farm_mesh_enqueue(1000001u, 0xFFFFFFu, 1, 501u, 0, 0, 0, dummy, 14, 1234u) == 0, "Mesh rejects hops_left == 0");
		CHECK(farm_mesh_enqueue(1000001u, 0xFFFFFFu, 1, 501u, 3, 0, 0, dummy, 14, 1234u) == 1, "Mesh enqueues valid relay");

		// Managed flooding: hearing another radio rebroadcast cancels ours
		farm_mesh_on_heard_relay(1000001u, 501u);
		farm_mesh_tx_t out;
		CHECK(farm_mesh_tick(2000u, 0, &out) == 0, "Managed flooding cancels queued copy when peer relays");
		farm_mesh_info_t mi; farm_mesh_info(&mi);
		CHECK(mi.cancelled_cnt == 1, "Managed flooding increments cancelled_cnt");

		// Backoff & channel-busy wait
		CHECK(farm_mesh_enqueue(1000001u, 0xFFFFFFu, 1, 502u, 2, 0, 0, dummy, 14, 7777u) == 1, "Mesh enqueues #502");
		CHECK(farm_mesh_tick(200u, 0, &out) == 0, "Mesh enforces >=300ms backoff");
		CHECK(farm_mesh_tick(1500u, 1, &out) == 0, "Mesh waits when channel is busy");
		CHECK(farm_mesh_tick(10u, 0, &out) == 1 && out.msg_id == 502u && out.hops_left == 2, "Mesh transmits once channel clears");

		// EMCON suppresses normal relay, allows Distress and silent Duress
		farm_emcon_set(1);
		CHECK(farm_mesh_enqueue(1000001u, 0xFFFFFFu, 1, 503u, 2, 0, 0, dummy, 14, 11u) == 0, "EMCON suppresses normal Mesh relay");
		CHECK(farm_mesh_enqueue(1000001u, 0xFFFFFFu, 1, 504u, 2, 1, 1, dummy, 14, 22u) == 1, "EMCON allows Duress Mesh relay");
		farm_mesh_info(&mi);
		uint32_t before_rel = mi.relayed_cnt;
		CHECK(mi.queued == 0, "Duress relay stays hidden from queued count");
		CHECK(farm_mesh_tick(2000u, 0, &out) == 1 && out.is_duress == 1, "Duress relay fires in EMCON");
		farm_mesh_info(&mi);
		CHECK(mi.relayed_cnt == before_rel, "Duress relay does not increment visible relayed_cnt");
		farm_emcon_set(0);

		// End-to-end delivery receipt
		farm_mesh_track_sent(1000002u, 9001u);
		farm_mesh_info(&mi);
		CHECK(mi.last_rcpt_dst == 1000002u && mi.last_rcpt_ok == 0, "Mesh tracks pending directed receipt");
		CHECK(farm_mesh_on_receipt(1000002u, 9001u) == 1, "Mesh matches incoming delivery receipt");
		farm_mesh_info(&mi);
		CHECK(mi.last_rcpt_ok == 1, "Mesh marks receipt delivered");
		farm_mesh_set_on(0);
	}

	// =========================================================================
	// 3. Voice Relay: opt-in, loop prevention, >8s freeze/clip, holdoff, EMCON
	// =========================================================================
	{
		farm_vrelay_reset();
		farm_replay_clear();
		farm_emcon_set(0);
		farm_vrelay_set_on(1);

		// Loop prevention: relayed marker ignored
		farm_vrelay_on_call_start(1000002u, 0xFFFFFFu, 1, 1, 1, 1, 1000001u);
		farm_vrelay_info_t vi; farm_vrelay_info(&vi);
		CHECK(vi.state == FARM_VR_IDLE, "Voice Relay ignores calls with relay-marker bit");

		// Self ID & non-fleet ignored
		farm_vrelay_on_call_start(1000001u, 0xFFFFFFu, 1, 1, 0, 1, 1000001u);
		farm_vrelay_info(&vi);
		CHECK(vi.state == FARM_VR_IDLE, "Voice Relay ignores own transmissions");
		farm_vrelay_on_call_start(9999999u, 0xFFFFFFu, 1, 1, 0, 1, 1000001u);
		farm_vrelay_info(&vi);
		CHECK(vi.state == FARM_VR_IDLE, "Voice Relay ignores non-fleet callers");

		// Valid encrypted farm call > 8s (450 frames -> freezes first 400 and flags clipped)
		farm_replay_rx_start(1000002u, 1000u);
		farm_vrelay_on_call_start(1000002u, 0xFFFFFFu, 1, 1, 0, 1, 1000001u);
		for (int i = 0; i < 450; i++) {
			uint8_t f9[9]; memset(f9, (uint8_t)(i & 0xFF), 9);
			farm_replay_rx_frame(f9);
		}
		farm_vrelay_on_call_end();
		farm_vrelay_job_t job;
		CHECK(farm_vrelay_tick(200u, 0, &job) == 0, "Voice Relay waits holdoff before TX");
		CHECK(farm_vrelay_tick(300u, 1, &job) == 0, "Voice Relay waits if channel busy");
		CHECK(farm_vrelay_tick(10u, 0, &job) == 1 && job.frames == 400 && job.clipped == 1, "Voice Relay starts TX with first 400 frames & clipped flag");
		uint8_t f9[9]; int got = 0;
		while (farm_vrelay_tx_next(f9)) {
			if (got == 0) CHECK(f9[0] == 0, "Voice Relay replays first frame (not ring-overwritten)");
			got++;
		}
		CHECK(got == 400, "Voice Relay yields all 400 frames");
		farm_vrelay_tx_done();
		farm_vrelay_info(&vi);
		CHECK(vi.state == FARM_VR_IDLE && vi.relayed_cnt == 1, "Voice Relay caps at 1 relay per call");
		farm_vrelay_set_on(0);
	}

	// =========================================================================
	// 4. Fleet Go Dark: 3x repeats, ACKs, Silent, Go Light, Dark Window schedule
	// =========================================================================
	{
		farm_emcon_set(0);
		farm_godark_start(0, 0, 11);
		int due = 0; uint8_t gl = 0, sil = 0, sq = 0;
		farm_godark_tick(1200u, &due, &gl, &sil, &sq);
		CHECK(due == 1 && gl == 0 && sil == 0 && sq == 11, "Go Dark repeat #2 at 1.2s");
		farm_godark_on_ack(1000002u, 11);
		farm_godark_on_ack(1000003u, 11);
		CHECK((farm_godark_state()->ack_mask & 0x06u) == 0x06u, "Go Dark records R2 & R3 ACKs");
		farm_godark_tick(1200u, &due, &gl, &sil, &sq);
		CHECK(due == 1 && farm_godark_state()->done == 1, "Go Dark repeat #3 completes");

		// Receiver: non-fleet rejected
		int wack = 0;
		CHECK(farm_godark_on_cmd(9999999u, 1, 0, 0, &wack) == 0, "Go Dark rejects non-fleet sender");
		// Receiver: normal Go Dark wants ACK, then enters EMCON after ACK TX
		CHECK(farm_godark_on_cmd(1000001u, 20, 0, 0, &wack) == 1 && wack == 1 && !farm_emcon_is_on(), "Go Dark normal requests tiny ACK first");
		farm_godark_after_ack_tx();
		CHECK(farm_emcon_is_on() == 1, "Go Dark enters EMCON right after ACK TX");
		// Receiver: duplicate seq ignored
		CHECK(farm_godark_on_cmd(1000001u, 20, 0, 0, &wack) == 0, "Go Dark dedupes same (src,seq)");
		// Receiver: Go Light releases EMCON
		CHECK(farm_godark_on_cmd(1000001u, 21, 1, 0, &wack) == 1 && wack == 1 && !farm_emcon_is_on(), "Go Light clears EMCON");
		// Receiver: Silent Go Dark enters EMCON immediately with NO ACK
		CHECK(farm_godark_on_cmd(1000001u, 22, 0, 1, &wack) == 1 && wack == 0 && farm_emcon_is_on() == 1, "Silent Go Dark enters EMCON with zero TX");
		farm_emcon_set(0);

		// Overnight Dark Window schedule (21:00 - 05:00 local)
		farm_dark_sched_set(1, 21, 5);
		farm_dark_sched_tick(1, 20);
		CHECK(!farm_emcon_is_on(), "Dark Window off at 20:00");
		farm_dark_sched_tick(1, 21);
		CHECK(farm_emcon_is_on() == 1, "Dark Window enters EMCON at 21:00");
		farm_dark_sched_tick(1, 2);
		CHECK(farm_emcon_is_on() == 1, "Dark Window stays EMCON at 02:00 (overnight wrap)");
		farm_dark_sched_tick(1, 5);
		CHECK(!farm_emcon_is_on(), "Dark Window exits EMCON at 05:00");
		farm_dark_sched_set(0, 21, 5);
	}

	// =========================================================================
	// 5. Key Rotation, 24h Grace RX, Multi-Block Seal, and OTA Rekey State Machine
	// =========================================================================
	{
		memset(fake_flash, 0xFF, sizeof fake_flash);
		farm_cov_reset_cache();
		farm_cov_init();
		crypt_set(PRIV_AES256, 0, 1, k0, 1);
		farm_key_boot_sync(PRIV_AES256, 1, k0, 1798500000ULL);

		// Multi-block 39-byte seal/open (WXK OFFER size)
		uint8_t big[39], big_orig[39], mac[2];
		for (int i = 0; i < 39; i++) big[i] = big_orig[i] = (uint8_t)(i * 7 + 3);
		CHECK(crypt_farm_seal(1000001u, 0x12345678u, 0, big, 39, mac) == 1, "crypt_farm_seal handles 39-byte WXK OFFER");
		CHECK(memcmp(big, big_orig, 39) != 0, "39-byte payload is encrypted");
		int slot_used = -1;
		CHECK(crypt_farm_open_ex(1000001u, 0x12345678u, 1, big, 39, mac, &slot_used) == 1 && slot_used == 0, "crypt_farm_open_ex decrypts 39-byte payload");
		CHECK(memcmp(big, big_orig, 39) == 0, "39-byte plaintext matches exactly");

		// Keygen + KCV
		uint8_t g1[32], g2[32], kcv1[6], kcv2[6];
		crypt_gen_key256(0x1111u, g1);
		crypt_gen_key256(0x2222u, g2);
		CHECK(memcmp(g1, g2, 32) != 0, "crypt_gen_key256 produces distinct 256-bit keys");
		crypt_key_kcv(g1, kcv1); crypt_key_kcv(g1, kcv2);
		CHECK(memcmp(kcv1, kcv2, 6) == 0, "crypt_key_kcv is deterministic");

		// 5a. OTA Rekey: ALL ACK -> COMMIT -> atomic switch
		CHECK(farm_rekey_start(0x1Fu, 1, 2, 0xCAFEu, 1000001u) == 1, "OTA Rekey starts on Radio 1");
		farm_rekey_tx_t tx; int sw = 0;
		// Collect offers to R2..R5
		uint8_t offered_key[32], offered_kcv[3], offered_sess = 0;
		int offers = 0;
		for (int step = 0; step < 8; step++) {
			if (farm_rekey_tick(1300u, 1, 1798500000ULL, &tx, &sw) && tx.kind == FARM_RK_TX_OFFER) {
				offers++;
				offered_sess = tx.session_id;
				memcpy(offered_key, tx.new_key, 32);
				memcpy(offered_kcv, tx.kcv, 3);
			}
		}
		CHECK(offers >= 4 && sw == 0 && crypt_key_id() == 1, "OTA Rekey sends OFFER to R2..R5 without switching TX");
		// ACK from R2, R3, R4 only (R5 misses!) -> MUST NOT commit!
		CHECK(farm_rekey_on_offer_ack(1000002u, offered_sess, offered_kcv) == 1, "R2 OFFER_ACK accepted");
		CHECK(farm_rekey_on_offer_ack(1000003u, offered_sess, offered_kcv) == 1, "R3 OFFER_ACK accepted");
		CHECK(farm_rekey_on_offer_ack(1000004u, offered_sess, offered_kcv) == 1, "R4 OFFER_ACK accepted");
		for (int s = 0; s < 10; s++) {
			farm_rekey_tick(1500u, 1, 1798500010ULL, &tx, &sw);
			CHECK(tx.kind != FARM_RK_TX_COMMIT && sw == 0, "OTA Rekey NEVER commits while R5 is missing");
		}
		// Now R5 ACKs -> transitions to COMMITTING!
		CHECK(farm_rekey_on_offer_ack(1000005u, offered_sess, offered_kcv) == 1, "R5 OFFER_ACK accepted");
		int saw_commit = 0, did_sw = 0;
		for (int s = 0; s < 6; s++) {
			if (farm_rekey_tick(1300u, 1, 1798500020ULL, &tx, &sw) && tx.kind == FARM_RK_TX_COMMIT) saw_commit++;
			if (sw) did_sw = 1;
		}
		CHECK(saw_commit == 3 && did_sw == 1 && crypt_key_id() == 2, "OTA Rekey commits 3x and switches after countdown");

		// 5b. 24-hour Grace-Window RX after switch
		// Encrypt a packet under OLD key k0 (kid=1), verify active key (kid=2) decrypts it via grace prev slot!
		uint8_t gpay[6] = { 10, 20, 30, 40, 50, 60 }, gorig[6], gmac[2];
		memcpy(gorig, gpay, 6);
		crypt_set(PRIV_AES256, 0, 1, k0, 1);
		crypt_farm_seal(1000002u, 0x88776655u, 0, gpay, 6, gmac);
		// Restore Radio 1's active key (kid=2) + grace prev (kid=1)
		farm_key_boot_sync(PRIV_AES256, 2, offered_key, 1798500020ULL + 43200ULL);
		int used = -1;
		uint8_t dec[6]; memcpy(dec, gpay, 6);
		CHECK(crypt_farm_open_ex(1000002u, 0x88776655u, 1, dec, 6, gmac, &used) == 1 && used == 1, "Grace RX decrypts old key within 24h (+12h)");
		CHECK(memcmp(dec, gorig, 6) == 0, "Grace RX recovers exact plaintext");
		// Also test DMR Voice PI header grace RX
		uint8_t pi_old[10] = { 0x25, 0x10, 1, 0x12, 0x34, 0x56, 0x78, 0, 0, 0 };
		crypt_rx_new(1); crypt_rx_pi(pi_old);
		CHECK(crypt_rx_state() == 1 && crypt_rx_matched_slot() == 1, "Voice PI header matches grace prev key within 24h");
		// After 24h (+86401s), grace expires!
		farm_key_rot_tick(1, 1798500020ULL + 86401ULL, &sw);
		memcpy(dec, gpay, 6);
		CHECK(crypt_farm_open_ex(1000002u, 0x88776655u, 1, dec, 6, gmac, &used) == 0, "Grace RX expires after 24h");

		// 5c. Abort safety
		CHECK(farm_rekey_start(0x1Fu, 2, 3, 0xBEEFu, 1000001u) == 1, "Start rekey #2 for abort test");
		int send_ab = 0; uint8_t ab_sess = 0;
		farm_rekey_abort(&send_ab, &ab_sess);
		CHECK(send_ab == 1 && crypt_key_id() == 2, "Abort sends ABORT and leaves active key untouched");

		// 5d. Receiver: OFFER -> Reboot mid-rekey -> Missed COMMIT -> Auto-Adopt on traffic!
		memset(fake_flash, 0xFF, sizeof fake_flash);
		farm_cov_reset_cache();
		farm_cov_init();
		crypt_set(PRIV_AES256, 0, 1, k0, 1);
		farm_key_boot_sync(PRIV_AES256, 1, k0, 1798500000ULL);
		uint8_t k1_kcv[6]; crypt_key_kcv(k1, k1_kcv);
		CHECK(farm_rekey_on_offer(1000001u, 9, 1, 2, k1_kcv, k1) == 1, "Receiver verifies KCV and stages OFFER");
		CHECK(crypt_key_id() == 1, "Receiver does NOT switch TX on OFFER alone");
		// Simulate reboot mid-rekey!
		farm_cov_reset_cache();
		farm_cov_init();
		farm_key_boot_sync(PRIV_AES256, 1, k0, 1798500100ULL);
		CHECK(crypt_key_id() == 1, "After reboot mid-rekey, active TX key is still old key (no brick)");
		// Now Radio 1 transmits under k1 (kid=2); receiver missed COMMIT, decodes via next slot -> auto-adopts!
		uint8_t npay[4] = { 1, 2, 3, 4 }, nmac[2];
		crypt_set(PRIV_AES256, 0, 2, k1, 1);
		crypt_farm_seal(1000001u, 0xAABBCCDDu, 0, npay, 4, nmac);
		// Restore receiver's state (active=k0, staged=k1)
		farm_key_boot_sync(PRIV_AES256, 1, k0, 1798500100ULL);
		int nused = -1;
		CHECK(crypt_farm_open_ex(1000001u, 0xAABBCCDDu, 1, npay, 4, nmac, &nused) == 1 && nused == 2, "Receiver decodes traffic under staged key");
		CHECK(farm_rekey_auto_adopt(1798500100ULL) == 1 && crypt_key_id() == 2, "Receiver auto-adopts staged key on missed COMMIT");

		// 5e. Scheduled Rotation Date Math
		memset(fake_flash, 0xFF, sizeof fake_flash);
		farm_cov_reset_cache();
		farm_cov_init();
		crypt_set(PRIV_AES256, 0, 1, k0, 1);
		farm_key_boot_sync(PRIV_AES256, 1, k0, 0);
		CHECK(farm_key_set_slot(1, 2, k1) == 1, "Populate key slot 1");
		uint64_t day0_s = farm_utc_epoch_s(2026, 12, 29, 12, 0, 0);
		uint32_t day0 = (uint32_t)(day0_s / 86400u);
		farm_key_rot_set(7, day0);
		sw = 0;
		CHECK(farm_key_rot_tick(1, day0_s + 6ULL * 86400ULL, &sw) == 0 && sw == 0 && crypt_key_id() == 1, "Scheduled rotation does not fire at +6d");
		CHECK(farm_key_rot_tick(1, day0_s + 7ULL * 86400ULL, &sw) == 1 && sw == 1 && crypt_key_id() == 2, "Scheduled rotation fires on GPS-UTC date (+7d)");
	}

	printf("homestead18_test: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
