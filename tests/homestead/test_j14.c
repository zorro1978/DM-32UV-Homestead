// 1.8-homestead Comprehensive Host Unit Test Suite (All 5 New Features + Invariants + FCV2->FCV3 Migration)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "version.h"
#include "settings.h"
#include "flash.h"
#include "farm.h"
#include "geo.h"
#include "contacts.h"

// Mock flash store (4 KB sector)
static uint8_t mock_flash[4096];
static int mock_flash_valid;
// Contacts sector (FLASH_CONTACTS): the Fleet Guard allowlist is the Private Call contacts saved here
static uint8_t mock_contacts[4096];
static void mock_contacts_clear(void) { memset(mock_contacts, 0xFF, sizeof mock_contacts); contacts_reload(); }
static void mock_contacts_add(uint32_t id, int priv, const char *name) {
	int n;
	if (memcmp(mock_contacts, "WXCT", 4)) {
		memset(mock_contacts, 0xFF, sizeof mock_contacts);
		memcpy(mock_contacts, "WXCT", 4);
		mock_contacts[6] = 16; mock_contacts[7] = 0;
		n = 0;
	} else n = mock_contacts[4] | mock_contacts[5] << 8;
	uint8_t *r = mock_contacts + 16 + 16 * n;
	r[0] = (uint8_t)id; r[1] = (uint8_t)(id >> 8); r[2] = (uint8_t)(id >> 16); r[3] = (uint8_t)(priv ? 1 : 0);
	memset(r + 4, 0, 12);
	strncpy((char *)r + 4, name, 12);
	n++;
	mock_contacts[4] = (uint8_t)n; mock_contacts[5] = (uint8_t)(n >> 8);
	contacts_reload();
}
int flash_read(uint32_t addr, void *out, uint32_t len) {
	if (addr >= FLASH_CONTACTS && addr + len <= FLASH_CONTACTS + 4096u) {
		memcpy(out, mock_contacts + (addr - FLASH_CONTACTS), len);
		return 1;
	}
	if (addr != FLASH_FARM_COV || !mock_flash_valid || len > sizeof mock_flash) return 0;
	memcpy(out, mock_flash, len);
	return 1;
}
int flash_save(uint32_t addr, const void *in, uint32_t len) {
	if (addr >= FLASH_CONTACTS && addr + len <= FLASH_CONTACTS + 4096u) {
		memcpy(mock_contacts + (addr - FLASH_CONTACTS), in, len);
		return 1;
	}
	if (addr != FLASH_FARM_COV || len > sizeof mock_flash) return 0;
	memcpy(mock_flash, in, len);
	mock_flash_valid = 1;
	return 1;
}

static uint32_t crc32_ref(const void *data, uint32_t len) {
	const uint8_t *p = data;
	uint32_t c = 0xFFFFFFFFu;
	for (uint32_t i = 0; i < len; i++) {
		c ^= p[i];
		for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
	}
	return ~c;
}

static int checks = 0;
#define CHK(expr) do { assert(expr); checks++; } while (0)

static void test_invariants_and_migration(void) {
	// 1. Hard invariants
	CHK(sizeof(saved_t) == 2120);
	CHK(strcmp(WAVEX_VERSION, "1.8-homestead") == 0);

	// 2. FCV2 -> FCV3 migration preserves all homestead13 fields and sets homestead14 defaults
	farm_store_v2_t v2;
	memset(&v2, 0, sizeof v2);
	v2.magic = 0x46435632u; // "FCV2"
	v2.seq = 42;
	v2.link_anchor_id = 1000002u;
	v2.night_mode = FARM_NIGHT_AUTO;
	v2.wp[0].valid = 1; v2.wp[0].lat_e5 = 4000000; v2.wp[0].lon_e5 = -8733720;
	v2.gf.enabled = 1; v2.gf.radius_idx = 2; v2.gf.trigger = FARM_GF_TRIG_BOTH;
	v2.crc = crc32_ref(&v2, (uint32_t)(sizeof v2 - sizeof v2.crc));
	memcpy(mock_flash, &v2, sizeof v2);
	mock_flash_valid = 1;

	farm_cov_reset_cache();
	farm_cov_init();
	CHK(farm_link_anchor_get() == 1000002u);
	CHK(farm_night_get_mode() == FARM_NIGHT_AUTO);
	CHK(farm_wp_get(0)->valid == 1 && farm_wp_get(0)->lat_e5 == 4000000);
	CHK(farm_gf_cfg()->enabled == 1 && farm_gf_cfg()->radius_idx == 2);
	// j14 defaults after v2 migration
	CHK(farm_batt_stepdown_is_on() == 1);
	CHK(farm_guard_is_on() == 1);
	CHK(farm_rfi_is_on() == 1);
	CHK(farm_homing_get_iv() == 30);

	// 3. FCV3 save & reload persistence
	farm_batt_set_stepdown(0);
	farm_guard_set_on(0);
	farm_rfi_set_on(0);
	farm_homing_set_iv(60);
	farm_cov_reset_cache();
	farm_cov_init();
	CHK(farm_batt_stepdown_is_on() == 0);
	CHK(farm_guard_is_on() == 0);
	CHK(farm_rfi_is_on() == 0);
	CHK(farm_homing_get_iv() == 60);
	// Restore defaults ON for subsequent tests
	farm_batt_set_stepdown(1);
	farm_guard_set_on(1);
	farm_rfi_set_on(1);
	farm_homing_set_iv(30);
}

static void test_feature1_voice_replay(void) {
	farm_replay_clear();
	farm_replay_info_t ri;
	farm_replay_info(&ri);
	CHK(ri.count == 0 && !ri.playing);
	CHK(farm_replay_start() == 0);

	// Record a real call of 25 frames (500 ms) from Radio 2
	farm_replay_rx_start(1000002u, 10000u);
	for (uint16_t i = 0; i < 25; i++) {
		uint8_t f[9] = { (uint8_t)i, (uint8_t)(i ^ 0x5A), 1, 2, 3, 4, 5, 6, 7 };
		farm_replay_rx_frame(f);
	}
	farm_replay_info(&ri);
	CHK(ri.caller_id == 1000002u && ri.count == 25 && ri.call_ms == 10000u);

	// Kerchunk (< 200 ms = 6 frames) from Radio 3 must NOT overwrite Radio 2's real call!
	farm_replay_rx_start(1000003u, 20000u);
	for (uint16_t i = 0; i < 6; i++) {
		uint8_t f[9] = { 0xEE, (uint8_t)i, 0, 0, 0, 0, 0, 0, 0 };
		farm_replay_rx_frame(f);
	}
	farm_replay_info(&ri);
	CHK(ri.caller_id == 1000002u && ri.count == 25);

	// Playback returns exact 25 frames in order and ends cleanly
	CHK(farm_replay_start() == 1);
	CHK(farm_replay_playing() == 1);
	for (uint16_t i = 0; i < 25; i++) {
		uint8_t out[9];
		CHK(farm_replay_next(out) == 1);
		CHK(out[0] == (uint8_t)i && out[1] == (uint8_t)(i ^ 0x5A));
	}
	CHK(farm_replay_playing() == 0);
	uint8_t dummy[9];
	CHK(farm_replay_next(dummy) == 0);

	// Ring wraparound: 450 frames (9.0 s) keeps last 400 frames (50..449)
	farm_replay_rx_start(1000004u, 30000u);
	for (uint16_t i = 0; i < 450; i++) {
		uint8_t f[9] = { (uint8_t)(i >> 8), (uint8_t)(i & 0xFF), 9, 8, 7, 6, 5, 4, 3 };
		farm_replay_rx_frame(f);
	}
	farm_replay_info(&ri);
	CHK(ri.caller_id == 1000004u && ri.count == FARM_REPLAY_MAX_FRAMES);
	CHK(farm_replay_start() == 1);
	for (uint16_t i = 0; i < 10; i++) {
		uint8_t out[9];
		CHK(farm_replay_next(out) == 1);
		uint16_t seq = (uint16_t)((out[0] << 8) | out[1]);
		CHK(seq == (uint16_t)(50 + i));
	}
	// Abort mid-playback
	farm_replay_abort();
	CHK(farm_replay_playing() == 0);
	CHK(farm_replay_next(dummy) == 0);
}

static void test_feature2_battery_sag(void) {
	farm_batt_reset();
	farm_batt_set_stepdown(1);
	int np = -1;

	// Healthy pack: 7900 -> 7650 mV (delta 250 mV) => OK, no stepdown
	farm_batt_tx_start(7900);
	CHK(farm_batt_tx_sample(7650, 300, 2, &np) == 0); // ignored < 400 ms
	CHK(farm_batt_tx_sample(7650, 450, 2, &np) == 0);
	CHK(farm_batt_state()->valid == 1);
	CHK(farm_batt_state()->status == FARM_BATT_OK);
	CHK(farm_batt_state()->delta_mv == 250);

	// Cold pack: 7700 -> 7150 mV (delta 550 mV) => COLD, no stepdown (> 6800 mV)
	farm_batt_tx_start(7700);
	CHK(farm_batt_tx_sample(7150, 500, 2, &np) == 0);
	CHK(farm_batt_state()->status == FARM_BATT_COLD);
	CHK(farm_batt_state()->delta_mv == 550);

	// Weak/sagging pack: 7500 -> 6650 mV => WEAK + Auto-Stepdown H(2)->M(1), cooldown, then M(1)->L(0)
	farm_batt_tx_start(7500);
	CHK(farm_batt_tx_sample(6650, 500, 2, &np) == 1 && np == 1);
	CHK(farm_batt_state()->status == FARM_BATT_WEAK);
	CHK(farm_batt_state()->stepdowns == 1);
	// Within 800 ms cooldown -> no immediate second step
	CHK(farm_batt_tx_sample(6600, 900, 1, &np) == 0);
	// After 800 ms cooldown -> step M(1)->L(0)
	CHK(farm_batt_tx_sample(6600, 1350, 1, &np) == 1 && np == 0);
	CHK(farm_batt_state()->stepdowns == 2);
	// Already at L(0) -> never steps below 0
	CHK(farm_batt_tx_sample(6500, 2500, 0, &np) == 0);

	// Disabled auto-stepdown -> classifies WEAK but does NOT step down
	farm_batt_set_stepdown(0);
	farm_batt_tx_start(7400);
	CHK(farm_batt_tx_sample(6600, 500, 2, &np) == 0);
	CHK(farm_batt_state()->status == FARM_BATT_WEAK);
	farm_batt_set_stepdown(1);

	// Battery telemetry byte pack/unpack & link check note
	uint8_t b = farm_batt_pack_byte(23, 1);
	uint8_t pct = 0, wk = 0;
	farm_batt_unpack_byte(b, &pct, &wk);
	CHK(pct == 23 && wk == 1);
	farm_link_start(1000002u, 7);
	CHK(farm_link_on_ack(1000002u, 7, -85, -88, 1, 0, 0xFF) == 1);
	farm_link_note_batt(23, 1);
	CHK(farm_link_state()->batt_pct == 23 && farm_link_state()->batt_weak == 1);
}

static void test_feature3_fleet_guard(void) {
	farm_act_clear();
	farm_guard_set_on(1);
	farm_guard_reset_state();

	// Fallback: no Private Call contacts saved -> any ID passes the ID check (AES-256 still required)
	mock_contacts_clear();
	CHK(farm_fleet_private_count() == 0);
	CHK(farm_fleet_is_member(3112345u) == 1);
	CHK(farm_guard_allow_data(3112345u, 0, 0, 1, -80, 900) == 0);	// cleartext still dropped
	CHK(farm_guard_allow_data(3112345u, 1, 0x55550001u, 1, -80, 950) == 1);
	farm_guard_reset_state();
	farm_act_clear();

	// Allowlist = Private Call contacts 1000001..1000005 (a Group Call contact is not a fleet member)
	mock_contacts_add(1000001u, 1, "Unit 1");
	mock_contacts_add(1000002u, 1, "Unit 2");
	mock_contacts_add(1000003u, 1, "Unit 3");
	mock_contacts_add(1000004u, 1, "Unit 4");
	mock_contacts_add(1000005u, 1, "Unit 5");
	mock_contacts_add(3112345u, 0, "Group TG");
	CHK(farm_fleet_private_count() == 5);
	CHK(farm_fleet_is_member(1000001u) == 1);
	CHK(farm_fleet_is_member(1000002u) == 1);
	CHK(farm_fleet_is_member(1000003u) == 1);
	CHK(farm_fleet_is_member(1000004u) == 1);
	CHK(farm_fleet_is_member(1000005u) == 1);
	CHK(farm_fleet_is_member(3112345u) == -1);

	// Outsider ID rejected & logged as UNAUTH
	CHK(farm_guard_allow_data(3112345u, 1, 0x11111111u, 1, -80, 1000) == 0);
	CHK(farm_guard_state()->unauth_cnt == 1);
	uint32_t asrc = 0; uint8_t akind = 0;
	CHK(farm_guard_take_alert(&asrc, &akind) == 1 && asrc == 3112345u && akind == 1);
	CHK(farm_act_get(0)->kind == FARM_ACT_UNAUTH);

	// Fleet ID with cleartext LRRP (aes_authenticated=0) on encrypted farm channel -> DROPPED!
	CHK(farm_guard_allow_data(1000002u, 0, 0, 1, -82, 2000) == 0);
	CHK(farm_guard_state()->unauth_cnt == 2);

	// Fleet ID with AES-256 auth & fresh nonce -> ALLOWED!
	CHK(farm_guard_allow_data(1000002u, 1, 0xAABBCC01u, 1, -82, 3000) == 1);
	// Same nonce replayed -> REJECTED & logged as REPLAY!
	CHK(farm_guard_allow_data(1000002u, 1, 0xAABBCC01u, 1, -82, 3500) == 0);
	CHK(farm_guard_state()->replay_cnt == 1);
	CHK(farm_guard_take_alert(&asrc, &akind) == 1 && asrc == 1000002u && akind == 2);
	CHK(farm_act_get(0)->kind == FARM_ACT_REPLAY);

	// Rolling 8-IV table evicts oldest after 8 more unique IVs
	for (uint32_t k = 2; k <= 9; k++)
		CHK(farm_guard_allow_data(1000002u, 1, 0xAABBCC00u + k, 1, -82, 4000 + k) == 1);
	// Voice cleartext on encrypted farm channel -> UNAUTH
	farm_guard_note_voice(1000003u, 0, 0, 1, -88, 5000);
	CHK(farm_guard_state()->unauth_cnt == 3);
	// Voice valid AES-256 MI then replayed MI -> REPLAY
	farm_guard_note_voice(1000003u, 1, 0xDEADBEEFu, 1, -88, 5100);
	CHK(farm_guard_state()->replay_cnt == 1);
	farm_guard_note_voice(1000003u, 1, 0xDEADBEEFu, 1, -88, 5200);
	CHK(farm_guard_state()->replay_cnt == 2);

	// On non-encrypted channel, standard interop allowed
	CHK(farm_guard_allow_data(3112345u, 0, 0, 0, -90, 6000) == 1);
}

static void test_feature4_rfi_and_hop(void) {
	farm_act_clear();
	farm_rfi_set_on(1);
	farm_rfi_reset();

	// 7.5 s of -84 dBm noise -> not yet alerted
	for (int i = 0; i < 15; i++) farm_rfi_tick(-84, 0, 1, 500, (uint32_t)(i * 500));
	CHK(farm_rfi_state()->alert_active == 0);
	// Another 0.5 s (total 8.0 s) -> RF JAM / RFI alert!
	farm_rfi_tick(-82, 0, 1, 500, 8000);
	CHK(farm_rfi_state()->alert_active == 1);
	int16_t dbm = 0;
	CHK(farm_rfi_take_alert(&dbm) == 1 && dbm == -82);
	CHK(farm_act_get(0)->kind == FARM_ACT_RFI);

	// Valid DMR sync clears alert immediately
	farm_rfi_tick(-80, 1, 1, 500, 8500);
	CHK(farm_rfi_state()->alert_active == 0 && farm_rfi_state()->high_ms == 0);

	// Deterministic Cross-Band Hop: VH1(0) -> UH1(2) -> VH2(1) -> UH2(3) -> VH1(0)
	uint32_t chs[4] = { 151820000u, 154570000u, 446000000u, 446100000u };
	CHK(farm_rfi_next_hop_idx(chs, 4, 0) == 2); // VH1 -> UH1
	CHK(farm_rfi_next_hop_idx(chs, 4, 2) == 1); // UH1 -> VH2
	CHK(farm_rfi_next_hop_idx(chs, 4, 1) == 3); // VH2 -> UH2
	CHK(farm_rfi_next_hop_idx(chs, 4, 3) == 0); // UH2 -> VH1
}

static void test_feature5_live_homing(void) {
	farm_homing_set_iv(30);
	farm_homing_start(1000002u, 1000);
	CHK(farm_homing_active() == 1);

	// Immediate ping on start
	uint32_t dst = 0;
	CHK(farm_homing_take_ping(&dst) == 1 && dst == 1000002u);
	CHK(farm_homing_take_ping(&dst) == 0);

	// 29 s -> no ping yet; +1 s (30 s) -> next silent ping due!
	farm_homing_tick(29000);
	CHK(farm_homing_take_ping(&dst) == 0);
	farm_homing_tick(1000);
	CHK(farm_homing_take_ping(&dst) == 1 && dst == 1000002u);

	// Update target position ~0.4 mi NE from the test origin
	CHK(farm_homing_update_pos(1000002u, 4000000, -8733720, 4000430, -8733160, 14, 2, 32000) == 1);
	const farm_homing_t *hm = farm_homing_state();
	CHK(hm->has_fix == 1 && hm->mi10 >= 3 && hm->mi10 <= 5);
	CHK(hm->bearing_deg >= 30 && hm->bearing_deg <= 60);
	CHK(hm->arrived == 0 && farm_homing_take_arrival_chime() == 0);

	// Target moves within 30 m -> ARRIVED + one-shot chime!
	CHK(farm_homing_update_pos(1000002u, 4000000, -8733720, 4000020, -8733720, 2, 0, 62000) == 1);
	CHK(farm_homing_state()->arrived == 1);
	CHK(farm_homing_take_arrival_chime() == 1);
	// Second update still inside 50 m -> no duplicate chime
	CHK(farm_homing_update_pos(1000002u, 4000000, -8733720, 4000015, -8733720, 0, 0xFF, 92000) == 1);
	CHK(farm_homing_take_arrival_chime() == 0);
	// Move > 75 m away -> re-arms arrival detection
	CHK(farm_homing_update_pos(1000002u, 4000000, -8733720, 4000130, -8733720, 5, 0, 122000) == 1);
	CHK(farm_homing_state()->arrived == 0);

	farm_homing_stop();
	CHK(farm_homing_active() == 0);
}

int main(void) {
	test_invariants_and_migration();
	test_feature1_voice_replay();
	test_feature2_battery_sag();
	test_feature3_fleet_guard();
	test_feature4_rfi_and_hop();
	test_feature5_live_homing();
	printf("test_j14: ALL %d CHECKS PASSED (sizeof(saved_t)=%zu, version=%s)\n",
	       checks, sizeof(saved_t), WAVEX_VERSION);
	return 0;
}
