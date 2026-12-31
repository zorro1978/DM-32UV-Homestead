// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32 (1.8-homestead14): Farm Suite core state & logic
#include "farm.h"
#include "contacts.h"
#include "flash.h"
#include "geo.h"
#include "crypt.h"
#include "fmath.h"
#include <string.h>
#include <stddef.h>

const char *const farm_dir8[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
const char *const farm_dir16[16] = {
	"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
	"S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"
};

// ============================================================================
// 1. Link-Margin Auto-Power
// ============================================================================
#define APWR_N 4
typedef struct {
	uint8_t used, vfo, zone, level, manual_lock, has_lvl;
	uint16_t idx;
	int16_t last_rssi;
	uint32_t last_ms;
} apwr_slot_t;

static uint8_t apwr_on;
static apwr_slot_t apwr_slots[APWR_N];

static apwr_slot_t *apwr_find(int vfo, int zone, int idx, int create)
{
	int free_i = -1;
	uint32_t oldest = 0xFFFFFFFFu;
	int oldest_i = 0;
	for (int i = 0; i < APWR_N; i++) {
		if (apwr_slots[i].used && apwr_slots[i].vfo == (uint8_t)vfo &&
		    apwr_slots[i].zone == (uint8_t)zone && apwr_slots[i].idx == (uint16_t)idx)
			return &apwr_slots[i];
		if (!apwr_slots[i].used && free_i < 0) free_i = i;
		if (apwr_slots[i].used && apwr_slots[i].last_ms < oldest) { oldest = apwr_slots[i].last_ms; oldest_i = i; }
	}
	if (!create) return 0;
	int pick = free_i >= 0 ? free_i : oldest_i;
	memset(&apwr_slots[pick], 0, sizeof apwr_slots[pick]);
	apwr_slots[pick].used = 1;
	apwr_slots[pick].vfo = (uint8_t)vfo;
	apwr_slots[pick].zone = (uint8_t)zone;
	apwr_slots[pick].idx = (uint16_t)idx;
	return &apwr_slots[pick];
}

static uint8_t apwr_level_hyst(int rssi, int has_prev, uint8_t prev)
{
	if (!has_prev) {
		if (rssi >= -80) return 0;
		if (rssi >= -102) return 1;
		return 2;
	}
	if (prev == 0) {
		if (rssi >= -83) return 0;
		if (rssi >= -102) return 1;
		return 2;
	}
	if (prev == 1) {
		if (rssi >= -77) return 0;
		if (rssi < -105) return 2;
		return 1;
	}
	if (rssi >= -77) return 0;
	if (rssi >= -99) return 1;
	return 2;
}

void farm_autopwr_set_on(int on)
{
	uint8_t nv = (uint8_t)(on != 0);
	if (nv && !apwr_on) farm_autopwr_clear_locks();
	apwr_on = nv;
}
int farm_autopwr_is_on(void) { return apwr_on; }

void farm_autopwr_note_rssi(int vfo, int zone, int idx, int rssi_dbm, uint32_t now_ms)
{
	if (rssi_dbm <= -140 || rssi_dbm >= 0) return;
	apwr_slot_t *s = apwr_find(vfo, zone, idx, 1);
	if (!s) return;
	s->last_rssi = (int16_t)rssi_dbm;
	s->last_ms = now_ms;
	s->level = apwr_level_hyst(rssi_dbm, s->has_lvl, s->level);
	s->has_lvl = 1;
}

void farm_autopwr_manual_lock(int vfo, int zone, int idx)
{
	apwr_slot_t *s = apwr_find(vfo, zone, idx, 1);
	if (s) s->manual_lock = 1;
}

void farm_autopwr_clear_locks(void)
{
	for (int i = 0; i < APWR_N; i++) apwr_slots[i].manual_lock = 0;
}

int farm_autopwr_get(int vfo, int zone, int idx, uint32_t now_ms, int *pwr_out)
{
	if (!apwr_on) return 0;
	apwr_slot_t *s = apwr_find(vfo, zone, idx, 0);
	if (!s || !s->has_lvl || s->manual_lock) return 0;
	if (now_ms - s->last_ms > FARM_APWR_STALE_MS) return 0;
	if (pwr_out) *pwr_out = s->level;
	return 1;
}

// ============================================================================
// 2. Silent Check-In Watch
// ============================================================================
static struct {
	uint32_t target_id;
	uint32_t interval_ms;
	uint32_t elapsed_ms;
	uint32_t retry_ms;
	uint8_t state;
	uint8_t ping_due;
	uint8_t alert_new;
	uint8_t alert_active;
} watch;

void farm_watch_set(uint32_t target_id, uint32_t interval_ms)
{
	memset(&watch, 0, sizeof watch);
	if (target_id && interval_ms) {
		watch.target_id = target_id;
		watch.interval_ms = interval_ms;
		watch.state = FARM_WATCH_ARMED;
	}
}

void farm_watch_get(uint32_t *target_id, uint32_t *interval_ms, uint32_t *rem_ms, int *state)
{
	if (target_id) *target_id = watch.target_id;
	if (interval_ms) *interval_ms = watch.interval_ms;
	if (rem_ms) *rem_ms = (watch.state == FARM_WATCH_ARMED && watch.interval_ms > watch.elapsed_ms)
		? (watch.interval_ms - watch.elapsed_ms) : 0u;
	if (state) *state = watch.state;
}

void farm_watch_heard(uint32_t src_id)
{
	if (!watch.target_id || !watch.interval_ms || src_id != watch.target_id) return;
	watch.elapsed_ms = 0;
	watch.retry_ms = 0;
	watch.state = FARM_WATCH_ARMED;
	watch.ping_due = 0;
	watch.alert_new = 0;
	watch.alert_active = 0;
}

void farm_watch_tick(uint32_t dt_ms)
{
	if (!watch.target_id || !watch.interval_ms) return;
	if (watch.state == FARM_WATCH_ARMED) {
		watch.elapsed_ms += dt_ms;
		if (watch.elapsed_ms >= watch.interval_ms) {
			watch.state = FARM_WATCH_PING1;
			watch.retry_ms = 0;
			watch.ping_due = 1;
		}
	} else if (watch.state == FARM_WATCH_PING1) {
		watch.retry_ms += dt_ms;
		if (watch.retry_ms >= FARM_WATCH_RETRY_MS) {
			watch.state = FARM_WATCH_PING2;
			watch.retry_ms = 0;
			watch.ping_due = 1;
		}
	} else if (watch.state == FARM_WATCH_PING2) {
		watch.retry_ms += dt_ms;
		if (watch.retry_ms >= FARM_WATCH_RETRY_MS) {
			watch.state = FARM_WATCH_MISSED;
			watch.alert_new = 1;
			watch.alert_active = 1;
		}
	}
}

int farm_watch_take_ping(uint32_t *dst_out)
{
	if (!watch.target_id || !watch.ping_due) return 0;
	watch.ping_due = 0;
	if (dst_out) *dst_out = watch.target_id;
	return 1;
}

int farm_watch_alert_take(uint32_t *target_out)
{
	if (!watch.alert_new) return 0;
	watch.alert_new = 0;
	if (target_out) *target_out = watch.target_id;
	return 1;
}

int farm_watch_alert_active(uint32_t *target_out)
{
	if (!watch.alert_active) return 0;
	if (target_out) *target_out = watch.target_id;
	return 1;
}

void farm_watch_alert_dismiss(void)
{
	watch.alert_new = 0;
	watch.alert_active = 0;
	if (watch.target_id && watch.interval_ms && watch.state == FARM_WATCH_MISSED) {
		watch.state = FARM_WATCH_ARMED;
		watch.elapsed_ms = 0;
		watch.retry_ms = 0;
	}
}

// ============================================================================
// 3. Persistent Farm Flash Store (v3 "FCV3" with v2 "FCV2" & v1 "FCOV" migration) + Coverage Map
// ============================================================================
#define FCOV_MAGIC_V1 0x46434F56u	// "FCOV" (homestead12)
#define FCOV_MAGIC_V2 0x46435632u	// "FCV2" (homestead13)
#define FCOV_MAGIC_V3 0x46435633u	// "FCV3" (homestead14)
#define FCOV_MAGIC_V4 0x46435634u	// "FCV4" (homestead17)
#define FCOV_MAGIC_V5 0x46435635u	// "FCV5" (homestead18)
#define FCOV_MAGIC_V6 0x46435636u	// "FCV6" (homestead19)
#define FCOV_LAZY_SAVE_N 8u

_Static_assert(offsetof(farm_store_v6_t, crc) == sizeof(farm_store_v6_t) - sizeof(uint32_t), "FCV6 trailing padding");

static farm_store_v6_t fstore;
static uint8_t fcov_inited, fcov_dirty_n;

static uint32_t fcov_crc32(const void *data, uint32_t len)
{
	const uint8_t *p = data;
	uint32_t c = 0xFFFFFFFFu;
	for (uint32_t i = 0; i < len; i++) {
		c ^= p[i];
		for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
	}
	return ~c;
}

void farm_cov_reset_cache(void)
{
	fcov_inited = 0;
	fcov_dirty_n = 0;
}

static void fstore_defaults(void)
{
	memset(&fstore, 0, sizeof fstore);
	fstore.magic = FCOV_MAGIC_V6;
	fstore.gf.radius_idx = 1;	// 0.5 mi default
	fstore.gf.trigger = FARM_GF_TRIG_BOTH;
	fstore.night_mode = FARM_NIGHT_OFF;
	fstore.batt_stepdown_on = 1;
	fstore.fleet_guard_on = 1;
	fstore.rfi_watch_on = 1;
	fstore.homing_iv_sec = 30;
	fstore.rfi_thresh_dbm = FARM_RFI_THRESH_DEFAULT_DBM;
	fstore.speed_limit_mph = 0;
	fstore.rot_period_min = 0;
	fstore.speed_parent_id = 0u;
	fstore.duress_pin_set = 0;
	memset(fstore.duress_pin, 0, sizeof fstore.duress_pin);
	fstore.mesh_on = 0;
	fstore.mesh_hop_limit = 3;
	fstore.voice_relay_on = 0;
	fstore.dark_sched_on = 0;
	fstore.dark_start_hh = 21;
	fstore.dark_end_hh = 5;
	fstore.key_active_slot = 0;
	fstore.key_prev_slot = 0xFF;
	fstore.key_rot_period_days = 0;
	fstore.key_rot_next_day = 0;
	fstore.key_switch_utc_s = 0;
	fstore.parked_mode = FARM_PARK_ASK;
	fstore.stun_active = 0;
	fstore.stun_pin_set = 0;
	fstore.untrust_mask = 0;
	memset(fstore.stun_pin_hash, 0, sizeof fstore.stun_pin_hash);
	fstore.sec_rx_ctr = 0;
	fstore.sec_tx_ctr = 0;
	fstore.parked_tx_pwr = 1;	// Mid default
	fstore.base_bridge_on = 0;
	fstore.base_vhf_idx = 0;	// VHF1
	fstore.base_uhf_idx = 2;	// UHF1
	fstore.base_wx_on = 0;
	fstore.base_wx_ch = 6;	// 162.550 MHz
	fstore.base_wx_min = 5;	// every 5 min
}

void farm_cov_init(void)
{
	if (fcov_inited) return;
	fcov_inited = 1;
	farm_store_v6_t tmp6;
	if (flash_read(FLASH_FARM_COV, &tmp6, sizeof tmp6) && tmp6.magic == FCOV_MAGIC_V6) {
		uint32_t expect = fcov_crc32(&tmp6, (uint32_t)(sizeof tmp6 - sizeof tmp6.crc));
		if (tmp6.crc == expect) {
			fstore = tmp6;
			if (fstore.gf.radius_idx >= FARM_GF_RADII_N) fstore.gf.radius_idx = 1;
			if (fstore.gf.trigger > FARM_GF_TRIG_BOTH) fstore.gf.trigger = FARM_GF_TRIG_BOTH;
			if (fstore.night_mode > FARM_NIGHT_AUTO) fstore.night_mode = FARM_NIGHT_OFF;
			if (fstore.homing_iv_sec != 30 && fstore.homing_iv_sec != 60) fstore.homing_iv_sec = 30;
			if (fstore.rfi_thresh_dbm > -60 || fstore.rfi_thresh_dbm < -125) fstore.rfi_thresh_dbm = FARM_RFI_THRESH_DEFAULT_DBM;
			if (!fstore.speed_parent_id) fstore.speed_parent_id = 0u;
			if (fstore.mesh_hop_limit < 1 || fstore.mesh_hop_limit > 4) fstore.mesh_hop_limit = 3;
			if (fstore.dark_start_hh > 23) fstore.dark_start_hh = 21;
			if (fstore.dark_end_hh > 23) fstore.dark_end_hh = 5;
			if (fstore.key_active_slot >= FARM_KEY_SLOTS) fstore.key_active_slot = 0;
			if (fstore.key_prev_slot >= FARM_KEY_SLOTS && fstore.key_prev_slot != 0xFF) fstore.key_prev_slot = 0xFF;
			if (fstore.parked_mode > FARM_PARK_BASE) fstore.parked_mode = FARM_PARK_ASK;
			if (fstore.parked_tx_pwr > 2) fstore.parked_tx_pwr = 1;
			if (fstore.base_vhf_idx > 1) fstore.base_vhf_idx = 0;
			if (fstore.base_uhf_idx < 2 || fstore.base_uhf_idx > 3) fstore.base_uhf_idx = 2;
			if (fstore.base_wx_ch >= FARM_NOAA_N) fstore.base_wx_ch = 6;
			if (fstore.base_wx_min < 1 || fstore.base_wx_min > 30) fstore.base_wx_min = 5;
			fstore.untrust_mask &= 0x1Fu;
			fcov_dirty_n = 0;
			return;
		}
	}
	// Migrate from homestead18 v5 ("FCV5")
	farm_store_v5_t tmp5;
	if (flash_read(FLASH_FARM_COV, &tmp5, sizeof tmp5) && tmp5.magic == FCOV_MAGIC_V5) {
		uint32_t expect = fcov_crc32(&tmp5, (uint32_t)(sizeof tmp5 - sizeof tmp5.crc));
		if (tmp5.crc == expect) {
			fstore_defaults();
			memcpy(&fstore, &tmp5, offsetof(farm_store_v5_t, crc));
			fstore.magic = FCOV_MAGIC_V6;
			if (fstore.gf.radius_idx >= FARM_GF_RADII_N) fstore.gf.radius_idx = 1;
			if (fstore.gf.trigger > FARM_GF_TRIG_BOTH) fstore.gf.trigger = FARM_GF_TRIG_BOTH;
			if (fstore.night_mode > FARM_NIGHT_AUTO) fstore.night_mode = FARM_NIGHT_OFF;
			if (fstore.homing_iv_sec != 30 && fstore.homing_iv_sec != 60) fstore.homing_iv_sec = 30;
			if (fstore.rfi_thresh_dbm > -60 || fstore.rfi_thresh_dbm < -125) fstore.rfi_thresh_dbm = FARM_RFI_THRESH_DEFAULT_DBM;
			if (!fstore.speed_parent_id) fstore.speed_parent_id = 0u;
			if (fstore.mesh_hop_limit < 1 || fstore.mesh_hop_limit > 4) fstore.mesh_hop_limit = 3;
			if (fstore.dark_start_hh > 23) fstore.dark_start_hh = 21;
			if (fstore.dark_end_hh > 23) fstore.dark_end_hh = 5;
			if (fstore.key_active_slot >= FARM_KEY_SLOTS) fstore.key_active_slot = 0;
			if (fstore.key_prev_slot >= FARM_KEY_SLOTS && fstore.key_prev_slot != 0xFF) fstore.key_prev_slot = 0xFF;
			fcov_dirty_n = 0;
			return;
		}
	}
	// Migrate from homestead17 v4 ("FCV4", or homestead17's v4 layout written with V3 magic)
	farm_store_v4_t tmp4;
	if (flash_read(FLASH_FARM_COV, &tmp4, sizeof tmp4) &&
	    (tmp4.magic == FCOV_MAGIC_V4 || tmp4.magic == FCOV_MAGIC_V3)) {
		uint32_t expect = fcov_crc32(&tmp4, (uint32_t)(sizeof tmp4 - sizeof tmp4.crc));
		if (tmp4.crc == expect) {
			fstore_defaults();
			fstore.seq = tmp4.seq;
			memcpy(fstore.b, tmp4.b, sizeof fstore.b);
			fstore.gf = tmp4.gf;
			memcpy(fstore.wp, tmp4.wp, sizeof fstore.wp);
			fstore.link_anchor_id = tmp4.link_anchor_id;
			fstore.night_mode = tmp4.night_mode;
			fstore.batt_stepdown_on = tmp4.batt_stepdown_on;
			fstore.fleet_guard_on = tmp4.fleet_guard_on;
			fstore.rfi_watch_on = tmp4.rfi_watch_on;
			fstore.homing_iv_sec = tmp4.homing_iv_sec;
			fstore.rfi_thresh_dbm = tmp4.rfi_thresh_dbm;
			fstore.speed_limit_mph = tmp4.speed_limit_mph;
			fstore.rot_period_min = tmp4.rot_period_min;
			fstore.speed_parent_id = tmp4.speed_parent_id;
			fstore.duress_pin_set = tmp4.duress_pin_set;
			memcpy(fstore.duress_pin, tmp4.duress_pin, 4);
			if (fstore.gf.radius_idx >= FARM_GF_RADII_N) fstore.gf.radius_idx = 1;
			if (fstore.gf.trigger > FARM_GF_TRIG_BOTH) fstore.gf.trigger = FARM_GF_TRIG_BOTH;
			if (fstore.night_mode > FARM_NIGHT_AUTO) fstore.night_mode = FARM_NIGHT_OFF;
			if (fstore.homing_iv_sec != 30 && fstore.homing_iv_sec != 60) fstore.homing_iv_sec = 30;
			if (fstore.rfi_thresh_dbm > -60 || fstore.rfi_thresh_dbm < -125) fstore.rfi_thresh_dbm = FARM_RFI_THRESH_DEFAULT_DBM;
			fcov_dirty_n = 0;
			return;
		}
	}
	farm_store_v3_t tmp3;
	if (flash_read(FLASH_FARM_COV, &tmp3, sizeof tmp3) && tmp3.magic == FCOV_MAGIC_V3) {
		uint32_t expect = fcov_crc32(&tmp3, (uint32_t)(sizeof tmp3 - sizeof tmp3.crc));
		if (tmp3.crc == expect) {
			fstore_defaults();
			fstore.seq = tmp3.seq;
			memcpy(fstore.b, tmp3.b, sizeof fstore.b);
			fstore.gf = tmp3.gf;
			memcpy(fstore.wp, tmp3.wp, sizeof fstore.wp);
			fstore.link_anchor_id = tmp3.link_anchor_id;
			fstore.night_mode = tmp3.night_mode;
			fstore.batt_stepdown_on = tmp3.batt_stepdown_on;
			fstore.fleet_guard_on = tmp3.fleet_guard_on;
			fstore.rfi_watch_on = tmp3.rfi_watch_on;
			fstore.homing_iv_sec = tmp3.homing_iv_sec;
			if (fstore.gf.radius_idx >= FARM_GF_RADII_N) fstore.gf.radius_idx = 1;
			if (fstore.gf.trigger > FARM_GF_TRIG_BOTH) fstore.gf.trigger = FARM_GF_TRIG_BOTH;
			if (fstore.night_mode > FARM_NIGHT_AUTO) fstore.night_mode = FARM_NIGHT_OFF;
			if (fstore.homing_iv_sec != 30 && fstore.homing_iv_sec != 60) fstore.homing_iv_sec = 30;
			fcov_dirty_n = 0;
			return;
		}
	}
	// Backward-compatible migration from homestead13 v2 ("FCV2")
	farm_store_v2_t tmp2;
	if (flash_read(FLASH_FARM_COV, &tmp2, sizeof tmp2) && tmp2.magic == FCOV_MAGIC_V2) {
		uint32_t expect = fcov_crc32(&tmp2, (uint32_t)(sizeof tmp2 - sizeof tmp2.crc));
		if (tmp2.crc == expect) {
			fstore_defaults();
			fstore.seq = tmp2.seq;
			memcpy(fstore.b, tmp2.b, sizeof fstore.b);
			fstore.gf = tmp2.gf;
			memcpy(fstore.wp, tmp2.wp, sizeof fstore.wp);
			fstore.link_anchor_id = tmp2.link_anchor_id;
			fstore.night_mode = tmp2.night_mode;
			if (fstore.gf.radius_idx >= FARM_GF_RADII_N) fstore.gf.radius_idx = 1;
			if (fstore.gf.trigger > FARM_GF_TRIG_BOTH) fstore.gf.trigger = FARM_GF_TRIG_BOTH;
			if (fstore.night_mode > FARM_NIGHT_AUTO) fstore.night_mode = FARM_NIGHT_OFF;
			fcov_dirty_n = 0;
			return;
		}
	}
	// Backward-compatible migration from homestead12 v1 ("FCOV")
	farm_cov_store_t tmp1;
	if (flash_read(FLASH_FARM_COV, &tmp1, sizeof tmp1) && tmp1.magic == FCOV_MAGIC_V1) {
		uint32_t expect = fcov_crc32(&tmp1, (uint32_t)(sizeof tmp1 - sizeof tmp1.crc));
		if (tmp1.crc == expect) {
			fstore_defaults();
			fstore.seq = tmp1.seq;
			memcpy(fstore.b, tmp1.b, sizeof fstore.b);
			fcov_dirty_n = 0;
			return;
		}
	}
	fstore_defaults();
	fcov_dirty_n = 0;
}

static int fstore_save_now(void)
{
	if (!fcov_inited) farm_cov_init();
	fstore.magic = FCOV_MAGIC_V6;
	fstore.seq++;
	fstore.crc = fcov_crc32(&fstore, (uint32_t)(sizeof fstore - sizeof fstore.crc));
	if (flash_save(FLASH_FARM_COV, &fstore, sizeof fstore)) {
		fcov_dirty_n = 0;
		return 1;
	}
	return 0;
}

void farm_cov_record_bearing(uint32_t freq_hz, int rssi_dbm, int bearing_deg, uint32_t metres)
{
	if (!fcov_inited) farm_cov_init();
	if (rssi_dbm <= -140 || rssi_dbm >= 0 || !freq_hz) return;
	int band = freq_hz >= 250000000u ? FARM_BAND_UHF : FARM_BAND_VHF;
	int brg = bearing_deg % 360;
	if (brg < 0) brg += 360;
	int sec = ((brg + 22) / 45) & 7;
	farm_cov_bucket_t *bk = &fstore.b[sec][band];
	if (bk->count >= 60000u) {
		bk->rssi_sum /= 2;
		bk->count /= 2;
	}
	bk->count++;
	bk->rssi_sum += rssi_dbm;
	uint32_t mi10 = (metres * 10u + 804u) / 1609u;
	if (mi10 > 65535u) mi10 = 65535u;
	if ((uint16_t)mi10 > bk->max_mi10) bk->max_mi10 = (uint16_t)mi10;
	if (fcov_dirty_n < 255) fcov_dirty_n++;
}

void farm_cov_record(uint32_t freq_hz, int rssi_dbm, int32_t my_lat_e5, int32_t my_lon_e5, int32_t src_lat_e5, int32_t src_lon_e5)
{
	if (my_lat_e5 == 0x7FFFFFFF || src_lat_e5 == 0x7FFFFFFF) return;
	uint32_t m = geo_metres_e5(my_lat_e5, my_lon_e5, src_lat_e5, src_lon_e5);
	int brg = geo_bearing_e5(my_lat_e5, my_lon_e5, src_lat_e5, src_lon_e5);
	farm_cov_record_bearing(freq_hz, rssi_dbm, brg, m);
}

const farm_cov_bucket_t *farm_cov_bucket(int sector, int band)
{
	if (!fcov_inited) farm_cov_init();
	return &fstore.b[sector & 7][band ? 1 : 0];
}

int farm_cov_best_band(int sector, int *diff_db)
{
	if (!fcov_inited) farm_cov_init();
	const farm_cov_bucket_t *v = &fstore.b[sector & 7][FARM_BAND_VHF];
	const farm_cov_bucket_t *u = &fstore.b[sector & 7][FARM_BAND_UHF];
	if (!v->count && !u->count) { if (diff_db) *diff_db = 0; return -1; }
	if (v->count && !u->count) { if (diff_db) *diff_db = 0; return FARM_BAND_VHF; }
	if (!v->count && u->count) { if (diff_db) *diff_db = 0; return FARM_BAND_UHF; }
	int va = (int)(v->rssi_sum / (int32_t)v->count);
	int ua = (int)(u->rssi_sum / (int32_t)u->count);
	int d = ua - va;
	if (diff_db) *diff_db = d >= 0 ? d : -d;
	if (d > 0) return FARM_BAND_UHF;
	if (d < 0) return FARM_BAND_VHF;
	return 2;
}

int farm_cov_save_if_dirty(int force)
{
	if (!fcov_inited || !fcov_dirty_n) return 0;
	if (!force && fcov_dirty_n < FCOV_LAZY_SAVE_N) return 0;
	return fstore_save_now();
}

void farm_cov_clear(void)
{
	if (!fcov_inited) farm_cov_init();
	memset(fstore.b, 0, sizeof fstore.b);
	fstore_save_now();
}

uint32_t farm_cov_total_samples(void)
{
	if (!fcov_inited) farm_cov_init();
	uint32_t t = 0;
	for (int s = 0; s < 8; s++) t += fstore.b[s][0].count + fstore.b[s][1].count;
	return t;
}

// ============================================================================
// 4. GPS-Free Find-Radio Beacon
// ============================================================================
static uint8_t bcn_enabled = 1;
static struct {
	uint8_t active;
	uint32_t requester;
	uint32_t rem_ms;
	uint32_t next_ms;
	uint32_t last_start_ms;
	uint8_t has_started;
} bcn_tgt;

void farm_bcn_set_enabled(int on) { bcn_enabled = (uint8_t)(on != 0); if (!bcn_enabled) farm_bcn_target_stop(); }
int farm_bcn_is_enabled(void) { return bcn_enabled; }

int farm_bcn_target_start(uint32_t requester_id, uint32_t now_ms)
{
	if (!bcn_enabled || !requester_id) return 0;
	if (bcn_tgt.active && bcn_tgt.has_started && now_ms - bcn_tgt.last_start_ms < 2000u) return 0;
	bcn_tgt.active = 1;
	bcn_tgt.requester = requester_id;
	bcn_tgt.rem_ms = FARM_BCN_DURATION_MS;
	bcn_tgt.next_ms = 400u;
	bcn_tgt.last_start_ms = now_ms;
	bcn_tgt.has_started = 1;
	return 1;
}

void farm_bcn_target_stop(void)
{
	bcn_tgt.active = 0;
	bcn_tgt.rem_ms = 0;
	bcn_tgt.next_ms = 0;
}

int farm_bcn_target_active(uint32_t *rem_ms_out)
{
	if (!bcn_tgt.active) return 0;
	if (rem_ms_out) *rem_ms_out = bcn_tgt.rem_ms;
	return 1;
}

void farm_bcn_target_tick(uint32_t dt_ms, int *chirp_due, int *rf_due, uint32_t *requester_out)
{
	if (chirp_due) *chirp_due = 0;
	if (rf_due) *rf_due = 0;
	if (!bcn_tgt.active) return;
	if (dt_ms >= bcn_tgt.rem_ms) {
		farm_bcn_target_stop();
		return;
	}
	bcn_tgt.rem_ms -= dt_ms;
	if (dt_ms >= bcn_tgt.next_ms) {
		bcn_tgt.next_ms = FARM_BCN_PERIOD_MS;
		if (chirp_due) *chirp_due = 1;
		if (rf_due) *rf_due = 1;
		if (requester_out) *requester_out = bcn_tgt.requester;
	} else {
		bcn_tgt.next_ms -= dt_ms;
	}
}

static struct {
	uint8_t active;
	uint8_t pulse_beep;
	uint32_t target_id;
	int16_t rssi;
	int16_t peak;
	uint32_t pulses;
	uint32_t last_ms;
	int16_t beep_hz;
} find_req;

void farm_find_start(uint32_t target_id, uint32_t now_ms)
{
	memset(&find_req, 0, sizeof find_req);
	find_req.active = target_id != 0;
	find_req.target_id = target_id;
	find_req.rssi = -130;
	find_req.peak = -130;
	find_req.last_ms = now_ms;
}

void farm_find_stop(void) { find_req.active = 0; find_req.pulse_beep = 0; }
int farm_find_active(void) { return find_req.active; }
uint32_t farm_find_target(void) { return find_req.target_id; }

int farm_find_beep_hz(int rssi_dbm)
{
	int r = rssi_dbm;
	if (r < -120) r = -120;
	if (r > -60) r = -60;
	return 450 + ((r + 120) * 1550) / 60;
}

void farm_find_note_rssi(uint32_t src_id, int rssi_dbm, uint32_t now_ms)
{
	if (!find_req.active || !src_id || src_id != find_req.target_id) return;
	if (rssi_dbm <= -140 || rssi_dbm >= 0) return;
	find_req.rssi = (int16_t)rssi_dbm;
	if (find_req.pulses == 0 || rssi_dbm > find_req.peak) find_req.peak = (int16_t)rssi_dbm;
	find_req.pulses++;
	find_req.last_ms = now_ms;	find_req.beep_hz = (int16_t)farm_find_beep_hz(rssi_dbm);
	find_req.pulse_beep = 1;
}

int farm_find_state(int *rssi_out, int *peak_out, uint32_t *pulses_out, uint32_t *age_ms_out, uint32_t now_ms)
{
	if (!find_req.active) return 0;
	if (rssi_out) *rssi_out = find_req.rssi;
	if (peak_out) *peak_out = find_req.peak;
	if (pulses_out) *pulses_out = find_req.pulses;
	if (age_ms_out) *age_ms_out = find_req.pulses ? (now_ms >= find_req.last_ms ? now_ms - find_req.last_ms : 0u) : 0xFFFFFFFFu;
	return 1;
}

int farm_find_take_pulse_beep(int *hz_out)
{
	if (!find_req.pulse_beep) return 0;
	find_req.pulse_beep = 0;
	if (hz_out) *hz_out = find_req.beep_hz;
	return 1;
}

// ============================================================================
// 5. 1-Key Silent Status Pings
// ============================================================================
const char *farm_status_label(uint8_t code)
{
	switch (code) {
	case FARM_STAT_COPY: return "COPY";
	case FARM_STAT_OMW:  return "ON MY WAY";
	case FARM_STAT_CALL: return "CALL ME";
	default: return "";
	}
}

// ============================================================================
// 6. Silent 1-Tap Link Check (WXL)
// ============================================================================
static farm_link_t flink;

void farm_link_anchor_set(uint32_t id)
{
	if (!fcov_inited) farm_cov_init();
	if (fstore.link_anchor_id == id) return;
	fstore.link_anchor_id = id;
	fstore_save_now();
}

uint32_t farm_link_anchor_get(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.link_anchor_id;
}

void farm_link_start(uint32_t target_id, uint8_t seq)
{
	memset(&flink, 0, sizeof flink);
	flink.state = FARM_LINK_WAIT;
	flink.target_id = target_id;
	flink.seq = seq;
	flink.hdg16 = 0xFF;
	flink.batt_pct = 0xFF;
	flink.max_spd_mph = 0xFF;
	flink.batt_weak = 0;
}

void farm_link_note_batt(uint8_t batt_pct, uint8_t batt_weak)
{
	flink.batt_pct = batt_pct <= 100 ? batt_pct : 0xFF;
	flink.batt_weak = (uint8_t)(batt_weak != 0);
}

void farm_link_note_max_spd(uint8_t max_spd_mph)
{
	flink.max_spd_mph = max_spd_mph;
}

int farm_link_on_ack(uint32_t src_id, uint8_t seq, int local_rssi, int remote_rssi, int has_gps, uint8_t spd_mph, uint8_t hdg16)
{
	if (flink.state != FARM_LINK_WAIT || !src_id || src_id != flink.target_id) return 0;
	if (seq != flink.seq) return 0;
	flink.state = FARM_LINK_OK;
	flink.local_rssi = (int8_t)(local_rssi < -128 ? -128 : local_rssi > -1 ? -1 : local_rssi);
	flink.remote_rssi = (int8_t)(remote_rssi < -128 ? -128 : remote_rssi > -1 ? -1 : remote_rssi);
	flink.has_gps = (uint8_t)(has_gps != 0);
	flink.spd_mph = spd_mph;
	flink.hdg16 = hdg16;
	return 1;
}

int farm_link_tick(uint32_t dt_ms)
{
	if (flink.state != FARM_LINK_WAIT) return 0;
	flink.elapsed_ms += dt_ms;
	if (flink.elapsed_ms >= FARM_LINK_TIMEOUT_MS) {
		flink.state = FARM_LINK_NONE;
		return 1;
	}
	return 0;
}

const farm_link_t *farm_link_state(void) { return &flink; }

// ============================================================================
// 7. GPS Geofence / Arrival Alert
// ============================================================================
const uint16_t farm_gf_radii_m[FARM_GF_RADII_N] = { 402u, 805u, 1609u, 3219u, 8047u };
const char *const farm_gf_radii_lbl[FARM_GF_RADII_N] = { "0.25mi", "0.5mi", "1.0mi", "2.0mi", "5.0mi" };

#define GF_SLOTS 8
typedef struct {
	uint32_t id;
	uint8_t inside;			// 0=outside, 1=inside
	uint8_t known;
} gf_slot_t;

static gf_slot_t gf_slots[GF_SLOTS];
static farm_gf_ev_t gf_ev;
static uint8_t gf_ev_pending, gf_ev_has_last;

const farm_gf_cfg_t *farm_gf_cfg(void)
{
	if (!fcov_inited) farm_cov_init();
	return &fstore.gf;
}

void farm_gf_reset_states(void)
{
	memset(gf_slots, 0, sizeof gf_slots);
}

void farm_gf_set(const farm_gf_cfg_t *cfg)
{
	if (!cfg) return;
	if (!fcov_inited) farm_cov_init();
	fstore.gf = *cfg;
	if (fstore.gf.radius_idx >= FARM_GF_RADII_N) fstore.gf.radius_idx = 1;
	if (fstore.gf.trigger > FARM_GF_TRIG_BOTH) fstore.gf.trigger = FARM_GF_TRIG_BOTH;
	farm_gf_reset_states();
	fstore_save_now();
}

int farm_gf_set_here(int32_t lat_e5, int32_t lon_e5)
{
	if (!fcov_inited) farm_cov_init();
	if (lat_e5 < -9000000 || lat_e5 > 9000000 || lon_e5 < -18000000 || lon_e5 > 18000000 || (!lat_e5 && !lon_e5)) return 0;
	fstore.gf.lat_e5 = lat_e5;
	fstore.gf.lon_e5 = lon_e5;
	fstore.gf.has_wp = 1;
	fstore.gf.mode = FARM_GF_MODE_SAVED;
	farm_gf_reset_states();
	fstore_save_now();
	return 1;
}

int farm_gf_center(int has_my_gps, int32_t my_lat, int32_t my_lon, int32_t *clat, int32_t *clon)
{
	if (!fcov_inited) farm_cov_init();
	if (fstore.gf.mode == FARM_GF_MODE_FOLLOW) {
		if (!has_my_gps) return 0;
		if (clat) *clat = my_lat;
		if (clon) *clon = my_lon;
		return 1;
	}
	if (fstore.gf.mode >= 2 && fstore.gf.mode < 2 + FARM_WP_N) {
		int s = fstore.gf.mode - 2;
		if (!fstore.wp[s].valid) return 0;
		if (clat) *clat = fstore.wp[s].lat_e5;
		if (clon) *clon = fstore.wp[s].lon_e5;
		return 1;
	}
	if (!fstore.gf.has_wp) return 0;
	if (clat) *clat = fstore.gf.lat_e5;
	if (clon) *clon = fstore.gf.lon_e5;
	return 1;
}

int farm_gf_update(uint32_t src_id, int32_t src_lat, int32_t src_lon, int has_my_gps, int32_t my_lat, int32_t my_lon)
{
	if (!fcov_inited) farm_cov_init();
	if (!fstore.gf.enabled || !src_id) return 0;
	int32_t clat = 0, clon = 0;
	if (!farm_gf_center(has_my_gps, my_lat, my_lon, &clat, &clon)) return 0;

	uint32_t dist_m = geo_metres_e5(clat, clon, src_lat, src_lon);
	uint32_t rad_m = farm_gf_radii_m[fstore.gf.radius_idx < FARM_GF_RADII_N ? fstore.gf.radius_idx : 1];
	uint32_t hyst_m = rad_m / 12u;	// ~8.3% hysteresis margin (min 40 m)
	if (hyst_m < 40u) hyst_m = 40u;

	int slot = -1;
	for (int i = 0; i < GF_SLOTS; i++) {
		if (gf_slots[i].known && gf_slots[i].id == src_id) { slot = i; break; }
		if (!gf_slots[i].known && slot < 0) slot = i;
	}
	if (slot < 0) slot = GF_SLOTS - 1;

	if (!gf_slots[slot].known || gf_slots[slot].id != src_id) {
		gf_slots[slot].id = src_id;
		gf_slots[slot].known = 1;
		gf_slots[slot].inside = (uint8_t)(dist_m <= rad_m);
		return 0;	// first fix initializes state without false transition
	}

	int prev = gf_slots[slot].inside;
	int next = prev;
	if (!prev && dist_m <= (rad_m > hyst_m ? rad_m - hyst_m : rad_m)) next = 1;
	else if (prev && dist_m >= rad_m + hyst_m) next = 0;
	if (next == prev) return 0;

	gf_slots[slot].inside = (uint8_t)next;
	int want = (next && (fstore.gf.trigger == FARM_GF_TRIG_ARRIVE || fstore.gf.trigger == FARM_GF_TRIG_BOTH)) ||
	           (!next && (fstore.gf.trigger == FARM_GF_TRIG_LEAVE || fstore.gf.trigger == FARM_GF_TRIG_BOTH));
	if (!want) return 0;

	gf_ev.id = src_id;
	gf_ev.arrived = (uint8_t)next;
	uint32_t mi10 = (dist_m * 10u + 804u) / 1609u;
	gf_ev.mi10 = (uint16_t)(mi10 > 9999u ? 9999u : mi10);
	gf_ev_pending = 1;
	gf_ev_has_last = 1;
	return 1;
}

int farm_gf_take_event(farm_gf_ev_t *out)
{
	if (!gf_ev_pending) return 0;
	gf_ev_pending = 0;
	if (out) *out = gf_ev;
	return 1;
}

int farm_gf_last_event(farm_gf_ev_t *out)
{
	if (!gf_ev_has_last) return 0;
	if (out) *out = gf_ev;
	return 1;
}

int farm_gf_tracked_count(void)
{
	int n = 0;
	for (int i = 0; i < GF_SLOTS; i++) if (gf_slots[i].known) n++;
	return n;
}

// ============================================================================
// 8. Last-5 Breadcrumb Trail per Radio (4 radios x 5 points)
// ============================================================================
typedef struct {
	uint32_t id;
	uint8_t count;
	uint8_t head;			// next write slot 0..4
	farm_bc_pt_t pts[FARM_BC_PTS];
} bc_radio_t;

static bc_radio_t bc_tab[FARM_BC_RADIOS];

// Last reported position for each configured fleet member. Keep only one in RAM;
// generic breadcrumb eviction must not discard the other fleet members' reports.
typedef struct {
	int32_t lat, lon;
	uint32_t t_ms, metres;
	uint8_t valid;
} cmd_position_t;
static cmd_position_t cmd_positions[FARM_FLEET_N];
static int32_t cmd_base_lat, cmd_base_lon;
static uint8_t cmd_base_valid;

void farm_bc_clear(void)
{
	memset(bc_tab, 0, sizeof bc_tab);
	memset(cmd_positions, 0, sizeof cmd_positions);
	cmd_base_valid = 0;
}

int farm_cmd_origin(int gps_ok, int32_t *lat, int32_t *lon)
{
	if (!lat || !lon) return FARM_CMD_NO_ORIGIN;
	if (gps_ok && *lat >= -9000000 && *lat <= 9000000 &&
	    *lon >= -18000000 && *lon <= 18000000 && (*lat || *lon))
		return FARM_CMD_GPS_ORIGIN;
	return farm_fixed_pos_apply(0, lat, lon) ? FARM_CMD_HOME_ORIGIN : FARM_CMD_NO_ORIGIN;
}

int farm_cmd_position(int slot, int origin, int32_t base_lat, int32_t base_lon,
                      uint32_t now_ms, farm_cmd_pos_t *out)
{
	if (!out) return 0;
	out->metres = FARM_CMD_DIST_UNKNOWN;
	out->age_ms = 0;
	if (slot < 0 || slot >= FARM_FLEET_N || !cmd_positions[slot].valid ||
	    !farm_fleet_is_trusted(farm_fleet_slot_id(slot))) return 0;
	cmd_position_t *cp = &cmd_positions[slot];
	out->age_ms = now_ms - cp->t_ms;
	if (!origin) return 1;
	if (!cmd_base_valid || cmd_base_lat != base_lat || cmd_base_lon != base_lon) {
		cmd_base_valid = 1; cmd_base_lat = base_lat; cmd_base_lon = base_lon;
		for (int i = 0; i < FARM_FLEET_N; i++) cmd_positions[i].metres = FARM_CMD_DIST_UNKNOWN;
	}
	if (cp->metres == FARM_CMD_DIST_UNKNOWN)
		cp->metres = geo_metres_e5(base_lat, base_lon, cp->lat, cp->lon);
	out->metres = cp->metres;
	return 1;
}

void farm_bc_record(uint32_t id, int32_t lat_e5, int32_t lon_e5, int rssi_dbm, uint32_t now_ms)
{
	if (!id || lat_e5 < -9000000 || lat_e5 > 9000000 || lon_e5 < -18000000 || lon_e5 > 18000000 || (!lat_e5 && !lon_e5)) return;
	int ci = farm_fleet_is_member(id);
	if (ci >= 0 && farm_fleet_is_trusted(id)) {
		cmd_position_t *cp = &cmd_positions[ci];
		if (!cp->valid || cp->lat != lat_e5 || cp->lon != lon_e5) cp->metres = FARM_CMD_DIST_UNKNOWN;
		cp->lat = lat_e5; cp->lon = lon_e5; cp->t_ms = now_ms; cp->valid = 1;
	}
	int slot = -1, free_i = -1, oldest_i = 0;
	uint32_t oldest_t = 0xFFFFFFFFu;
	for (int i = 0; i < FARM_BC_RADIOS; i++) {
		if (bc_tab[i].id == id) { slot = i; break; }
		if (!bc_tab[i].id && free_i < 0) free_i = i;
		if (bc_tab[i].id && bc_tab[i].count) {
			int last = (bc_tab[i].head + FARM_BC_PTS - 1) % FARM_BC_PTS;
			if (bc_tab[i].pts[last].t_ms < oldest_t) { oldest_t = bc_tab[i].pts[last].t_ms; oldest_i = i; }
		}
	}
	if (slot < 0) {
		slot = free_i >= 0 ? free_i : oldest_i;
		memset(&bc_tab[slot], 0, sizeof bc_tab[slot]);
		bc_tab[slot].id = id;
	}
	bc_radio_t *r = &bc_tab[slot];
	if (r->count > 0) {
		int last = (r->head + FARM_BC_PTS - 1) % FARM_BC_PTS;
		uint32_t dm = geo_metres_e5(r->pts[last].lat_e5, r->pts[last].lon_e5, lat_e5, lon_e5);
		uint32_t dt = now_ms >= r->pts[last].t_ms ? now_ms - r->pts[last].t_ms : 0u;
		// Dedup stationary radio so travel trail isn't overwritten by identical points
		if (dm < 15u || (dm < 25u && dt < 10000u)) {
			r->pts[last].t_ms = now_ms;
			if (rssi_dbm > -140 && rssi_dbm < 0) r->pts[last].rssi = (int8_t)rssi_dbm;
			return;
		}
	}
	farm_bc_pt_t *p = &r->pts[r->head];
	p->lat_e5 = lat_e5;
	p->lon_e5 = lon_e5;
	p->t_ms = now_ms;
	p->rssi = (int8_t)(rssi_dbm < -128 ? -128 : rssi_dbm > -1 ? -1 : rssi_dbm);
	p->valid = 1;
	r->head = (uint8_t)((r->head + 1) % FARM_BC_PTS);
	if (r->count < FARM_BC_PTS) r->count++;
}

int farm_bc_count_ids(void)
{
	int n = 0;
	for (int i = 0; i < FARM_BC_RADIOS; i++) if (bc_tab[i].id && bc_tab[i].count) n++;
	return n;
}

uint32_t farm_bc_id_at(int idx)
{
	int n = 0;
	for (int i = 0; i < FARM_BC_RADIOS; i++) {
		if (bc_tab[i].id && bc_tab[i].count) {
			if (n == idx) return bc_tab[i].id;
			n++;
		}
	}
	return 0;
}

int farm_bc_get(uint32_t id, farm_bc_pt_t out[FARM_BC_PTS])
{
	for (int i = 0; i < FARM_BC_RADIOS; i++) {
		if (bc_tab[i].id == id && bc_tab[i].count) {
			int n = bc_tab[i].count;
			for (int k = 0; k < n; k++) {
				int p = (bc_tab[i].head + FARM_BC_PTS - 1 - k) % FARM_BC_PTS;
				out[k] = bc_tab[i].pts[p];
			}
			return n;
		}
	}
	return 0;
}

int farm_bc_move_dir(uint32_t id, int *dir8_out)
{
	farm_bc_pt_t pts[FARM_BC_PTS];
	int n = farm_bc_get(id, pts);
	if (n < 2) return 0;
	// Vector from oldest recorded point to newest point
	uint32_t dm = geo_metres_e5(pts[n - 1].lat_e5, pts[n - 1].lon_e5, pts[0].lat_e5, pts[0].lon_e5);
	if (dm < 15u) return 0;
	int brg = geo_bearing_e5(pts[n - 1].lat_e5, pts[n - 1].lon_e5, pts[0].lat_e5, pts[0].lon_e5);
	if (dir8_out) *dir8_out = ((brg + 22) / 45) & 7;
	return 1;
}

// ============================================================================
// 9. Encrypted Distress Burst (WXD)
// ============================================================================
static struct {
	uint8_t active;
	uint8_t burst_due;
	uint32_t rem_ms;
	uint32_t tx_count;
	uint32_t acked_by;
} dtx;

static struct {
	uint8_t active;
	uint8_t has_gps;
	uint8_t encrypted;
	uint8_t is_duress;
	uint32_t from_id;
	uint32_t rx_ms;
} drx;

void farm_distress_tx_start(uint32_t now_ms)
{
	(void)now_ms;
	dtx.active = 1;
	dtx.burst_due = 1;
	dtx.rem_ms = FARM_DISTRESS_PERIOD_MS;
	dtx.tx_count = 0;
	dtx.acked_by = 0;
}

void farm_distress_tx_stop(void)
{
	dtx.active = 0;
	dtx.burst_due = 0;
	dtx.rem_ms = 0;
}

int farm_distress_tx_active(void) { return dtx.active; }

void farm_distress_tx_acked(uint32_t by_id)
{
	if (!dtx.active || !by_id) return;
	dtx.active = 0;
	dtx.burst_due = 0;
	dtx.acked_by = by_id;
}

int farm_distress_tx_tick(uint32_t dt_ms)
{
	if (!dtx.active) return 0;
	if (dtx.burst_due) {
		dtx.burst_due = 0;
		dtx.rem_ms = FARM_DISTRESS_PERIOD_MS;
		dtx.tx_count++;
		return 1;
	}
	if (dt_ms >= dtx.rem_ms) {
		dtx.rem_ms = FARM_DISTRESS_PERIOD_MS;
		dtx.tx_count++;
		return 1;
	}
	dtx.rem_ms -= dt_ms;
	return 0;
}

void farm_distress_tx_state(int *active, uint32_t *rem_ms, uint32_t *tx_count, uint32_t *acked_by)
{
	if (active) *active = dtx.active;
	if (rem_ms) *rem_ms = dtx.rem_ms;
	if (tx_count) *tx_count = dtx.tx_count;
	if (acked_by) *acked_by = dtx.acked_by;
}

void farm_distress_rx_trigger_ex(uint32_t from_id, int has_gps, int encrypted, int is_duress, uint32_t now_ms)
{
	drx.active = 1;
	drx.from_id = from_id;
	drx.has_gps = (uint8_t)(has_gps != 0);
	drx.encrypted = (uint8_t)(encrypted != 0);
	drx.is_duress = (uint8_t)(is_duress != 0);
	drx.rx_ms = now_ms;
}

void farm_distress_rx_trigger(uint32_t from_id, int has_gps, int encrypted, uint32_t now_ms)
{
	farm_distress_rx_trigger_ex(from_id, has_gps, encrypted, 0, now_ms);
}

int farm_distress_rx_is_duress(void) { return drx.active && drx.is_duress; }

static struct {
	uint8_t active;
	uint8_t burst_due;
	uint32_t rem_ms;
} dur_tx;

void farm_duress_tx_start(uint32_t now_ms)
{
	(void)now_ms;
	dur_tx.active = 1;
	dur_tx.burst_due = 1;
	dur_tx.rem_ms = FARM_DISTRESS_PERIOD_MS;
}

void farm_duress_tx_stop(void)
{
	dur_tx.active = 0;
	dur_tx.burst_due = 0;
	dur_tx.rem_ms = 0;
}

int farm_duress_tx_active(void) { return dur_tx.active; }

int farm_duress_tx_tick(uint32_t dt_ms)
{
	if (!dur_tx.active) return 0;
	if (dur_tx.burst_due) {
		dur_tx.burst_due = 0;
		dur_tx.rem_ms = FARM_DISTRESS_PERIOD_MS;
		return 1;
	}
	if (dt_ms >= dur_tx.rem_ms) {
		dur_tx.rem_ms = FARM_DISTRESS_PERIOD_MS;
		return 1;
	}
	dur_tx.rem_ms -= dt_ms;
	return 0;
}

int farm_duress_pin_is_set(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.duress_pin_set != 0;
}

int farm_duress_pin_check(const char attempt[4])
{
	if (!fcov_inited) farm_cov_init();
	if (!fstore.duress_pin_set || !attempt) return 0;
	return memcmp(fstore.duress_pin, attempt, 4) == 0;
}

void farm_duress_pin_set(const char pin4[4])
{
	if (!fcov_inited) farm_cov_init();
	memcpy(fstore.duress_pin, pin4, 4);
	fstore.duress_pin_set = 1;
	fstore_save_now();
}

void farm_duress_pin_clear(void)
{
	if (!fcov_inited) farm_cov_init();
	fstore.duress_pin_set = 0;
	memset(fstore.duress_pin, 0, sizeof fstore.duress_pin);
	fstore_save_now();
}

int farm_distress_rx_active(uint32_t *from_id, int *has_gps, int *encrypted)
{
	if (!drx.active) return 0;
	if (from_id) *from_id = drx.from_id;
	if (has_gps) *has_gps = drx.has_gps;
	if (encrypted) *encrypted = drx.encrypted;
	return 1;
}

void farm_distress_rx_dismiss(void) { drx.active = 0; }

// ============================================================================
// 10. Saved Farm Waypoints ("Guide Me Back")
// ============================================================================
const char *const farm_wp_names[FARM_WP_N] = { "Home", "Bin", "Gate", "Eqpt", "Fence", "Pin 6" };

const farm_wp_t *farm_wp_get(int slot)
{
	if (!fcov_inited) farm_cov_init();
	if (slot < 0 || slot >= FARM_WP_N) return 0;
	return &fstore.wp[slot];
}

int farm_wp_set(int slot, int32_t lat_e5, int32_t lon_e5)
{
	if (!fcov_inited) farm_cov_init();
	if (slot < 0 || slot >= FARM_WP_N) return 0;
	if (lat_e5 < -9000000 || lat_e5 > 9000000 || lon_e5 < -18000000 || lon_e5 > 18000000 || (!lat_e5 && !lon_e5)) return 0;
	fstore.wp[slot].lat_e5 = lat_e5;
	fstore.wp[slot].lon_e5 = lon_e5;
	fstore.wp[slot].valid = 1;
	fstore_save_now();
	return 1;
}

int farm_wp_clear(int slot)
{
	if (!fcov_inited) farm_cov_init();
	if (slot < 0 || slot >= FARM_WP_N) return 0;
	memset(&fstore.wp[slot], 0, sizeof fstore.wp[slot]);
	fstore_save_now();
	return 1;
}

int farm_wp_count(void)
{
	if (!fcov_inited) farm_cov_init();
	int n = 0;
	for (int i = 0; i < FARM_WP_N; i++) if (fstore.wp[i].valid) n++;
	return n;
}

// ============================================================================
// 11. Offline GPS Sunrise / Sunset & Last-Light Countdown (via geo_sun_alt)
// ============================================================================
static double jdn_utc0(int y, int m, int d)
{
	if (m <= 2) { y--; m += 12; }
	int a = y / 100;
	int b = 2 - a + a / 4;
	int32_t j = (int32_t)(365.25 * (y + 4716)) + (int32_t)(30.6001 * (m + 1)) + d + b - 1524;
	return (double)j - 0.5;	// JD at 00:00 UTC
}

static int find_crossing(double jd0, double lat, double lon, double target_alt, int rising, int start_min, int end_min)
{
	int lo = start_min, hi = end_min;
	double a0 = geo_sun_alt(jd0 + (double)lo / 1440.0, lat, lon);
	double a1 = geo_sun_alt(jd0 + (double)hi / 1440.0, lat, lon);
	if (rising ? !(a0 <= target_alt && a1 >= target_alt) : !(a0 >= target_alt && a1 <= target_alt)) return -1;
	for (int it = 0; it < 12; it++) {
		int mid = (lo + hi) / 2;
		double am = geo_sun_alt(jd0 + (double)mid / 1440.0, lat, lon);
		if (rising ? (am < target_alt) : (am > target_alt)) lo = mid;
		else hi = mid;
	}
	return (lo + hi + 1) / 2;
}
int farm_daylight_calc(int year_full, int month, int day, int utc_h, int utc_m, int tz_off_min,
                       int32_t lat_e5, int32_t lon_e5, farm_daylight_t *out)
{
	if (!out) return 0;
	memset(out, 0, sizeof *out);
	if (year_full < 2000 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
	if (lat_e5 < -8500000 || lat_e5 > 8500000 || (!lat_e5 && !lon_e5)) return 0;

	double lat = (double)lat_e5 * 1e-5;
	double lon = (double)lon_e5 * 1e-5;
	double jd_utc0 = jdn_utc0(year_full, month, day);
	// Local midnight in JD (if local date differs from UTC date, shift to local day containing now)
	int now_utc_min = utc_h * 60 + utc_m;
	int now_loc_min = now_utc_min + tz_off_min;
	double jd_loc0 = jd_utc0 - (double)tz_off_min / 1440.0;
	if (now_loc_min < 0) { now_loc_min += 1440; jd_loc0 -= 1.0; }
	else if (now_loc_min >= 1440) { now_loc_min -= 1440; jd_loc0 += 1.0; }

	// Find solar noon (max altitude in 30-min steps across local day)
	int noon_m = 720;
	double max_alt = -90.0;
	for (int m = 300; m <= 1140; m += 30) {
		double a = geo_sun_alt(jd_loc0 + (double)m / 1440.0, lat, lon);
		if (a > max_alt) { max_alt = a; noon_m = m; }
	}
	int rise = find_crossing(jd_loc0, lat, lon, -0.833, 1, 0, noon_m);
	int set  = find_crossing(jd_loc0, lat, lon, -0.833, 0, noon_m, 1440);
	int dusk = find_crossing(jd_loc0, lat, lon, -6.0,   0, noon_m, 1440);
	if (rise < 0 || set < 0) return 0;
	if (dusk < 0) dusk = set + 30;

	out->valid = 1;
	out->rise_h = (uint8_t)((rise / 60) % 24); out->rise_m = (uint8_t)(rise % 60);
	out->set_h  = (uint8_t)((set  / 60) % 24); out->set_m  = (uint8_t)(set  % 60);
	out->dusk_h = (uint8_t)((dusk / 60) % 24); out->dusk_m = (uint8_t)(dusk % 60);
	out->is_night = (uint8_t)(now_loc_min < rise || now_loc_min >= set);
	out->min_to_set  = (int16_t)(set - now_loc_min);
	out->min_to_dusk = (int16_t)(dusk - now_loc_min);
	out->min_to_rise = (int16_t)(now_loc_min < rise ? (rise - now_loc_min) : (1440 - now_loc_min + rise));
	return 1;
}

// ============================================================================
// 12. Speed & Heading Telemetry
// ============================================================================
#define MOTION_N 6
static farm_motion_t mot_tab[MOTION_N];

uint8_t farm_gps_mph(uint16_t speed_kmh10)
{
	uint32_t mph = ((uint32_t)speed_kmh10 * 621u + 5000u) / 10000u;
	return (uint8_t)(mph > 255u ? 255u : mph);
}

uint8_t farm_gps_hdg16(uint16_t course10, int have_course)
{
	if (!have_course) return 0xFF;
	uint32_t c = course10 % 3600u;
	return (uint8_t)(((c + 112u) / 225u) & 15u);
}

void farm_motion_note(uint32_t id, uint8_t spd_mph, uint8_t hdg16)
{
	if (!id) return;
	int slot = -1;
	for (int i = 0; i < MOTION_N; i++) {
		if (mot_tab[i].valid && mot_tab[i].id == id) { slot = i; break; }
		if (!mot_tab[i].valid && slot < 0) slot = i;
	}
	if (slot < 0) slot = MOTION_N - 1;
	mot_tab[slot].id = id;
	mot_tab[slot].spd_mph = spd_mph;
	mot_tab[slot].hdg16 = hdg16;
	mot_tab[slot].valid = 1;
}

int farm_motion_get(uint32_t id, uint8_t *spd_mph, uint8_t *hdg16)
{
	if (!id) return 0;
	for (int i = 0; i < MOTION_N; i++) {
		if (mot_tab[i].valid && mot_tab[i].id == id) {
			if (spd_mph) *spd_mph = mot_tab[i].spd_mph;
			if (hdg16) *hdg16 = mot_tab[i].hdg16;
			return 1;
		}
	}
	return 0;
}

char *farm_motion_fmt(char *p, uint8_t spd_mph, uint8_t hdg16)
{
	if (spd_mph < 2) {
		const char *s = "Stopped";
		while (*s) *p++ = *s++;
		*p = 0;
		return p;
	}
	char t[4]; int n = 0; uint8_t v = spd_mph;
	do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 3);
	while (n) *p++ = t[--n];
	*p++ = 'm'; *p++ = 'p'; *p++ = 'h';
	if (hdg16 < 16) {
		*p++ = ' ';
		const char *d = farm_dir16[hdg16];
		while (*d) *p++ = *d++;
	}
	*p = 0;
	return p;
}

// ============================================================================
// 13. Solo Antenna & Coverage Auto-Echo Mode (RAM-only, disarms on reboot)
// ============================================================================
static struct {
	uint8_t on;
	uint8_t active_rx;
	uint8_t pending;
	uint32_t src_id;
	int8_t peak_rssi;
	uint32_t wait_ms;
} echo_st;

void farm_echo_set(int on)
{
	echo_st.on = (uint8_t)(on != 0);
	if (!echo_st.on) { echo_st.active_rx = 0; echo_st.pending = 0; }
}
int farm_echo_is_on(void) { return echo_st.on; }

void farm_echo_note_rx(uint32_t src_id, int rssi_dbm)
{
	if (!echo_st.on || !src_id || rssi_dbm <= -140 || rssi_dbm >= 0) return;
	int8_t r = (int8_t)(rssi_dbm < -128 ? -128 : rssi_dbm);
	if (!echo_st.active_rx || echo_st.src_id != src_id) {
		echo_st.active_rx = 1;
		echo_st.src_id = src_id;
		echo_st.peak_rssi = r;
	} else if (r > echo_st.peak_rssi) {
		echo_st.peak_rssi = r;
	}
}

void farm_echo_on_call_end(void)
{
	if (!echo_st.on || !echo_st.active_rx || !echo_st.src_id) return;
	echo_st.active_rx = 0;
	echo_st.pending = 1;
	echo_st.wait_ms = FARM_ECHO_DELAY_MS;
}

int farm_echo_tick(uint32_t dt_ms, uint32_t *dst_out, int8_t *rssi_out)
{
	if (!echo_st.on || !echo_st.pending) return 0;
	if (dt_ms < echo_st.wait_ms) { echo_st.wait_ms -= dt_ms; return 0; }
	echo_st.pending = 0;
	if (dst_out) *dst_out = echo_st.src_id;
	if (rssi_out) *rssi_out = echo_st.peak_rssi;
	return 1;
}

// ============================================================================
// 14. Auto-Sunset Night Mode
// ============================================================================
static uint8_t night_active_now;

void farm_night_set_mode(int mode)
{
	if (!fcov_inited) farm_cov_init();
	if (mode < 0 || mode > FARM_NIGHT_AUTO) mode = FARM_NIGHT_OFF;
	fstore.night_mode = (uint8_t)mode;
	if (mode == FARM_NIGHT_OFF) night_active_now = 0;
	else if (mode == FARM_NIGHT_ON) night_active_now = 1;
	fstore_save_now();
}

int farm_night_get_mode(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.night_mode;
}

int farm_night_update_solar(int is_night_now)
{
	if (!fcov_inited) farm_cov_init();
	uint8_t want = fstore.night_mode == FARM_NIGHT_ON ? 1 :
	               fstore.night_mode == FARM_NIGHT_AUTO ? (uint8_t)(is_night_now != 0) : 0;
	if (want == night_active_now) return 0;
	night_active_now = want;
	return 1;
}

int farm_night_is_active(void) { return night_active_now; }

// ============================================================================
// 15. Missed Activity Log (8-entry RAM ring buffer)
// ============================================================================
static farm_act_t act_buf[FARM_ACT_N];
static uint8_t act_head, act_cnt;

void farm_act_clear(void) { memset(act_buf, 0, sizeof act_buf); act_head = act_cnt = 0; }

void farm_act_add(uint32_t id, uint8_t kind, int rssi_dbm, uint32_t now_ms, int has_dist, uint16_t mi10, uint8_t dir8)
{
	if (!id || !kind) return;
	farm_act_t *a = &act_buf[act_head];
	a->id = id;
	a->t_ms = now_ms;
	a->rssi = (int8_t)(rssi_dbm < -128 ? -128 : rssi_dbm > -1 ? -1 : rssi_dbm);
	a->kind = kind;
	a->mi10 = has_dist ? mi10 : 0xFFFFu;
	a->dir8 = (uint8_t)(dir8 & 7u);
	a->valid = 1;
	act_head = (uint8_t)((act_head + 1) % FARM_ACT_N);
	if (act_cnt < FARM_ACT_N) act_cnt++;
}

int farm_act_count(void) { return act_cnt; }

const farm_act_t *farm_act_get(int idx)
{
	if (idx < 0 || idx >= act_cnt) return 0;
	int p = (act_head + FARM_ACT_N - 1 - idx) % FARM_ACT_N;
	return &act_buf[p];
}

const char *farm_act_kind_label(uint8_t kind)
{
	switch (kind) {
	case FARM_ACT_VOICE:    return "VOICE";
	case FARM_ACT_COPY:     return "COPY";
	case FARM_ACT_OMW:      return "ON WAY";
	case FARM_ACT_CALL:     return "CALL ME";
	case FARM_ACT_PIN:      return "PIN";
	case FARM_ACT_ECHO:     return "ECHO";
	case FARM_ACT_LINK:     return "LINK";
	case FARM_ACT_DISTRESS: return "SOS!";
	case FARM_ACT_UNAUTH:   return "UNAUTH";
	case FARM_ACT_REPLAY:   return "REPLAY";
	case FARM_ACT_RFI:      return "RFI!";
	case FARM_ACT_MOVE:     return "MOVE";
	case FARM_ACT_SPEED:    return "SPEED";
	case FARM_ACT_RANGE:    return "RANGE";
	case FARM_ACT_DURESS:   return "DURESS!";
	default: return "?";
	}
}

// ============================================================================
// 16. Last-Call DMR Voice Replay (~8 s AMBE+2 Ring Buffer)
// ============================================================================
static uint8_t replay_buf[FARM_REPLAY_MAX_FRAMES][9];
static uint8_t replay_stage[FARM_REPLAY_MIN_FRAMES][9];
static uint32_t replay_caller_id, replay_call_ms;
static uint32_t replay_cand_id, replay_cand_ms;
static uint16_t replay_head, replay_count, replay_play_idx;
static uint8_t replay_stage_n, replay_promoted, replay_is_playing;

static uint8_t vr_rec_freeze_first8, vr_clipped_cur;

extern void mc_replay_changed(int available, uint32_t caller) __attribute__((weak));
void farm_replay_clear(void)
{
	if (mc_replay_changed) mc_replay_changed(0, 0);
	replay_caller_id = replay_call_ms = 0;
	replay_cand_id = replay_cand_ms = 0;
	replay_head = replay_count = replay_play_idx = 0;
	replay_stage_n = replay_promoted = replay_is_playing = 0;
}

void farm_replay_rx_start(uint32_t src_id, uint32_t now_ms)
{
	replay_cand_id = src_id;
	replay_cand_ms = now_ms;
	replay_stage_n = 0;
	replay_promoted = 0;
}

void farm_replay_rx_frame(const uint8_t frame9[9])
{
	if (!frame9) return;
	if (!replay_promoted) {
		if (replay_stage_n < FARM_REPLAY_MIN_FRAMES) {
			memcpy(replay_stage[replay_stage_n++], frame9, 9);
		}
		if (replay_stage_n >= FARM_REPLAY_MIN_FRAMES) {
			// Real call (>= 200 ms): promote staging frames into the main ring buffer
			replay_is_playing = 0;
			replay_play_idx = 0;
			replay_caller_id = replay_cand_id;
			replay_call_ms = replay_cand_ms;
			if (mc_replay_changed) mc_replay_changed(1, replay_caller_id);
			for (uint16_t i = 0; i < FARM_REPLAY_MIN_FRAMES; i++)
				memcpy(replay_buf[i], replay_stage[i], 9);
			replay_head = FARM_REPLAY_MIN_FRAMES;
			replay_count = FARM_REPLAY_MIN_FRAMES;
			replay_promoted = 1;
		}
		return;
	}
	if (vr_rec_freeze_first8 && replay_count >= FARM_REPLAY_MAX_FRAMES) {
		vr_clipped_cur = 1;
		return;
	}
	memcpy(replay_buf[replay_head], frame9, 9);
	replay_head = (uint16_t)((replay_head + 1u) % FARM_REPLAY_MAX_FRAMES);
	if (replay_count < FARM_REPLAY_MAX_FRAMES) replay_count++;
}

int farm_replay_start(void)
{
	if (replay_count < FARM_REPLAY_MIN_FRAMES) return 0;
	replay_play_idx = 0;
	replay_is_playing = 1;
	return 1;
}

int farm_replay_next(uint8_t frame_out[9])
{
	if (!replay_is_playing || replay_play_idx >= replay_count) {
		replay_is_playing = 0;
		return 0;
	}
	uint32_t oldest = (replay_head + FARM_REPLAY_MAX_FRAMES - replay_count) % FARM_REPLAY_MAX_FRAMES;
	uint32_t pos = (oldest + replay_play_idx) % FARM_REPLAY_MAX_FRAMES;
	if (frame_out) memcpy(frame_out, replay_buf[pos], 9);
	replay_play_idx++;
	if (replay_play_idx >= replay_count) replay_is_playing = 0;
	return 1;
}

void farm_replay_abort(void) { replay_is_playing = 0; }
int farm_replay_playing(void) { return replay_is_playing; }

void farm_replay_info(farm_replay_info_t *out)
{
	if (!out) return;
	out->caller_id = replay_caller_id;
	out->call_ms = replay_call_ms;
	out->count = replay_count;
	out->play_idx = replay_play_idx;
	out->playing = replay_is_playing;
}

// ============================================================================
// 17. Battery Load-Sag Diagnostics & Cold-Weather Auto-Stepdown
// ============================================================================
static farm_batt_t batt_st;
static uint32_t batt_last_step_ms;
static uint8_t batt_has_step;

void farm_batt_reset(void)
{
	memset(&batt_st, 0, sizeof batt_st);
	batt_last_step_ms = 0;
	batt_has_step = 0;
}

void farm_batt_set_stepdown(int on)
{
	if (!fcov_inited) farm_cov_init();
	fstore.batt_stepdown_on = (uint8_t)(on != 0);
	batt_st.auto_stepdown = fstore.batt_stepdown_on;
	fstore_save_now();
}

int farm_batt_stepdown_is_on(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.batt_stepdown_on != 0;
}

void farm_batt_tx_start(uint16_t v_idle_mv)
{
	if (!fcov_inited) farm_cov_init();
	batt_st.auto_stepdown = fstore.batt_stepdown_on;
	if (v_idle_mv >= 4000u && v_idle_mv <= 10000u) batt_st.v_idle_mv = v_idle_mv;
	batt_st.v_load_mv = 0;
	batt_st.delta_mv = 0;
	batt_last_step_ms = 0;
	batt_has_step = 0;
}

int farm_batt_tx_sample(uint16_t v_load_mv, uint32_t tx_elapsed_ms, int cur_pwr, int *new_pwr_out)
{
	if (!fcov_inited) farm_cov_init();
	batt_st.auto_stepdown = fstore.batt_stepdown_on;
	if (v_load_mv < 4000u || v_load_mv > 10000u || tx_elapsed_ms < 400u) return 0;
	if (!batt_st.v_load_mv || v_load_mv < batt_st.v_load_mv) batt_st.v_load_mv = v_load_mv;
	uint16_t d = (batt_st.v_idle_mv > batt_st.v_load_mv) ? (uint16_t)(batt_st.v_idle_mv - batt_st.v_load_mv) : 0u;
	batt_st.delta_mv = d;
	if (d > batt_st.worst_delta_mv) batt_st.worst_delta_mv = d;
	batt_st.valid = 1;
	if (batt_st.v_load_mv < FARM_BATT_SAG_FLOOR_MV || d >= FARM_BATT_WEAK_DELTA_MV)
		batt_st.status = FARM_BATT_WEAK;
	else if (d >= FARM_BATT_COLD_DELTA_MV)
		batt_st.status = FARM_BATT_COLD;
	else
		batt_st.status = FARM_BATT_OK;

	if (fstore.batt_stepdown_on && cur_pwr > 0 && v_load_mv < FARM_BATT_SAG_FLOOR_MV) {
		if (!batt_has_step || (tx_elapsed_ms - batt_last_step_ms >= FARM_BATT_STEP_COOL_MS)) {
			batt_has_step = 1;
			batt_last_step_ms = tx_elapsed_ms;
			batt_st.stepdowns++;
			if (new_pwr_out) *new_pwr_out = cur_pwr - 1;
			return 1;
		}
	}
	return 0;
}

const farm_batt_t *farm_batt_state(void)
{
	if (!fcov_inited) farm_cov_init();
	batt_st.auto_stepdown = fstore.batt_stepdown_on;
	return &batt_st;
}

const char *farm_batt_status_label(uint8_t status)
{
	if (status == FARM_BATT_WEAK) return "WEAK";
	if (status == FARM_BATT_COLD) return "COLD";
	return "OK";
}

uint8_t farm_batt_pack_byte(uint8_t pct, int weak)
{
	if (pct > 100u) pct = 100u;
	return (uint8_t)((pct & 0x7Fu) | (weak ? 0x80u : 0u));
}

void farm_batt_unpack_byte(uint8_t b, uint8_t *pct_out, uint8_t *weak_out)
{
	uint8_t p = (uint8_t)(b & 0x7Fu);
	if (p > 100u) p = 100u;
	if (pct_out) *pct_out = p;
	if (weak_out) *weak_out = (uint8_t)((b & 0x80u) != 0);
}

// ============================================================================
// 18. Strict Fleet Allowlist for LRRP/Data + Spoof/Replay Alert
// ============================================================================
static uint32_t guard_ivs[FARM_FLEET_N][FARM_IV_HIST_N];
static uint8_t guard_iv_head[FARM_FLEET_N];
static uint8_t guard_iv_cnt[FARM_FLEET_N];
static farm_guard_t guard_st;

int farm_fleet_private_count(void)
{
	int n = contacts_count(), privs = 0;
	for (int i = 0; i < n; i++) {
		contact_t c;
		if (contacts_get(i, &c) && c.priv && c.id) privs++;
	}
	return privs;
}

uint32_t farm_fleet_slot_id(int slot)
{
	if (slot < 0 || slot >= FARM_FLEET_N) return 0;
	int n = contacts_count(), idx = 0;
	for (int i = 0; i < n; i++) {
		contact_t c;
		if (!contacts_get(i, &c) || !c.priv || !c.id) continue;
		if (idx == slot) return c.id;
		idx++;
	}
	return 0;
}

int farm_fleet_is_member(uint32_t id)
{
	if (!id) return -1;
	int n = contacts_count(), privs = 0;
	for (int i = 0; i < n; i++) {
		contact_t c;
		if (!contacts_get(i, &c) || !c.priv || !c.id) continue;
		if (c.id == id) return privs < FARM_FLEET_N ? privs : (FARM_FLEET_N - 1);
		privs++;
	}
	return -1;	// homestead6: no Private Call contacts means nobody is a fleet member (was: everyone)
}

void farm_guard_set_on(int on)
{
	if (!fcov_inited) farm_cov_init();
	fstore.fleet_guard_on = (uint8_t)(on != 0);
	guard_st.enabled = fstore.fleet_guard_on;
	fstore_save_now();
}

int farm_guard_is_on(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.fleet_guard_on != 0;
}

void farm_guard_reset_state(void)
{
	memset(guard_ivs, 0, sizeof guard_ivs);
	memset(guard_iv_head, 0, sizeof guard_iv_head);
	memset(guard_iv_cnt, 0, sizeof guard_iv_cnt);
	memset(&guard_st, 0, sizeof guard_st);
	if (!fcov_inited) farm_cov_init();
	guard_st.enabled = fstore.fleet_guard_on;
}

int farm_guard_check_iv(uint32_t src_id, uint32_t iv)
{
	if (!iv) return 0;
	int slot = farm_fleet_is_member(src_id);
	if (slot < 0) return 0;
	uint8_t n = guard_iv_cnt[slot];
	for (uint8_t i = 0; i < n; i++) {
		if (guard_ivs[slot][i] == iv) return 0;	// REPLAY!
	}
	guard_ivs[slot][guard_iv_head[slot]] = iv;
	guard_iv_head[slot] = (uint8_t)((guard_iv_head[slot] + 1u) % FARM_IV_HIST_N);
	if (guard_iv_cnt[slot] < FARM_IV_HIST_N) guard_iv_cnt[slot]++;
	return 1;
}

static void guard_flag(uint32_t src_id, uint8_t kind, int rssi_dbm, uint32_t now_ms)
{
	if (kind == 1) guard_st.unauth_cnt++;
	else guard_st.replay_cnt++;
	guard_st.last_src = src_id ? src_id : 1u;
	guard_st.last_kind = kind;
	guard_st.alert_new = 1;
	farm_act_add(guard_st.last_src, kind == 1 ? FARM_ACT_UNAUTH : FARM_ACT_REPLAY,
	             rssi_dbm, now_ms, 0, 0, 0);
}

int farm_guard_allow_data(uint32_t src_id, int aes_authenticated, uint32_t nonce,
                          int on_enc_farm_ch, int rssi_dbm, uint32_t now_ms)
{
	if (!fcov_inited) farm_cov_init();
	guard_st.enabled = fstore.fleet_guard_on;
	if (!fstore.fleet_guard_on || !on_enc_farm_ch) return 1;
	if (!farm_fleet_is_trusted(src_id) || !aes_authenticated) {
		guard_flag(src_id, 1, rssi_dbm, now_ms);
		return 0;
	}
	if (!farm_guard_check_iv(src_id, nonce)) {
		guard_flag(src_id, 2, rssi_dbm, now_ms);
		return 0;
	}
	return 1;
}

void farm_guard_note_voice(uint32_t src_id, int crypt_state, uint32_t mi,
                           int on_enc_farm_ch, int rssi_dbm, uint32_t now_ms)
{
	if (!fcov_inited) farm_cov_init();
	guard_st.enabled = fstore.fleet_guard_on;
	if (!fstore.fleet_guard_on || !on_enc_farm_ch || !src_id) return;
	if (!farm_fleet_is_trusted(src_id) || crypt_state != 1) {
		guard_flag(src_id, 1, rssi_dbm, now_ms);
		return;
	}
	if (mi && !farm_guard_check_iv(src_id, mi)) {
		guard_flag(src_id, 2, rssi_dbm, now_ms);
	}
}

const farm_guard_t *farm_guard_state(void)
{
	if (!fcov_inited) farm_cov_init();
	guard_st.enabled = fstore.fleet_guard_on;
	return &guard_st;
}

int farm_guard_take_alert(uint32_t *src_out, uint8_t *kind_out)
{
	if (!guard_st.alert_new) return 0;
	guard_st.alert_new = 0;
	if (src_out) *src_out = guard_st.last_src;
	if (kind_out) *kind_out = guard_st.last_kind;
	return 1;
}

// ============================================================================
// 19. Silent RF Jamming / RFI Watch + 1-Tap Cross-Band Hop
// ============================================================================
static farm_rfi_t rfi_st;

void farm_rfi_set_on(int on)
{
	if (!fcov_inited) farm_cov_init();
	fstore.rfi_watch_on = (uint8_t)(on != 0);
	rfi_st.enabled = fstore.rfi_watch_on;
	if (!rfi_st.enabled) { rfi_st.high_ms = 0; rfi_st.alert_active = 0; rfi_st.alert_new = 0; }
	fstore_save_now();
}

int farm_rfi_is_on(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.rfi_watch_on != 0;
}

void farm_rfi_reset(void)
{
	memset(&rfi_st, 0, sizeof rfi_st);
	rfi_st.cur_dbm = -128;
	rfi_st.peak_dbm = -128;
	if (!fcov_inited) farm_cov_init();
	rfi_st.enabled = fstore.rfi_watch_on;
}

void farm_rfi_set_thresh(int8_t dbm)
{
	if (!fcov_inited) farm_cov_init();
	if (dbm < -120) dbm = -120;
	if (dbm > -65) dbm = -65;
	fstore.rfi_thresh_dbm = dbm;
	rfi_st.thresh_dbm = dbm;
	fstore_save_now();
}

int8_t farm_rfi_get_thresh(void)
{
	if (!fcov_inited) farm_cov_init();
	if (fstore.rfi_thresh_dbm > -60 || fstore.rfi_thresh_dbm < -125) fstore.rfi_thresh_dbm = FARM_RFI_THRESH_DEFAULT_DBM;
	return fstore.rfi_thresh_dbm;
}

void farm_rfi_tick(int rssi_dbm, int valid_sync, int on_enc_farm_ch, uint32_t dt_ms, uint32_t now_ms)
{
	if (!fcov_inited) farm_cov_init();
	rfi_st.enabled = fstore.rfi_watch_on;
	rfi_st.thresh_dbm = farm_rfi_get_thresh();
	int thresh = (int)rfi_st.thresh_dbm;
	int clear_dbm = thresh - 3;
	if (rssi_dbm > -150 && rssi_dbm < 0) rfi_st.cur_dbm = (int16_t)rssi_dbm;
	if (!rfi_st.enabled || !on_enc_farm_ch) {
		rfi_st.high_ms = 0;
		rfi_st.alert_active = 0;
		rfi_st.dismissed = 0;
		rfi_st.clear_ms = 0;
		return;
	}
	if (valid_sync) {
		rfi_st.high_ms = 0;
		return;
	}
	if (rfi_st.dismissed) {
		if (rssi_dbm <= clear_dbm) {
			rfi_st.clear_ms += dt_ms;
			if (rfi_st.clear_ms >= FARM_RFI_REARM_CLEAR_MS) {
				rfi_st.dismissed = 0;
				rfi_st.clear_ms = 0;
			}
		} else {
			rfi_st.clear_ms = 0;
		}
		return;
	}
	if (rssi_dbm > thresh) {
		if (!rfi_st.high_ms || rssi_dbm > rfi_st.peak_dbm) rfi_st.peak_dbm = (int16_t)rssi_dbm;
		rfi_st.high_ms += dt_ms;
		if (rfi_st.high_ms > FARM_RFI_HOLD_MS && !rfi_st.alert_active) {
			rfi_st.alert_active = 1;
			rfi_st.alert_new = 1;
			farm_act_add(1u, FARM_ACT_RFI, rfi_st.peak_dbm, now_ms, 0, 0, 0);
		}
	} else if (rssi_dbm <= clear_dbm) {
		rfi_st.high_ms = 0;
	}
}

const farm_rfi_t *farm_rfi_state(void)
{
	if (!fcov_inited) farm_cov_init();
	rfi_st.enabled = fstore.rfi_watch_on;
	return &rfi_st;
}

int farm_rfi_take_alert(int16_t *dbm_out)
{
	if (!rfi_st.alert_new) return 0;
	rfi_st.alert_new = 0;
	if (dbm_out) *dbm_out = rfi_st.peak_dbm;
	return 1;
}

void farm_rfi_dismiss(void)
{
	rfi_st.alert_active = 0;
	rfi_st.alert_new = 0;
	rfi_st.high_ms = 0;
	rfi_st.dismissed = 1;
	rfi_st.clear_ms = 0;
}

int farm_rfi_next_hop_idx(const uint32_t *ch_rx_hz, int n, int cur_idx)
{
	if (!ch_rx_hz || n <= 1) return -1;
	int vhf[16], uhf[16], nv = 0, nu = 0;
	for (int i = 0; i < n; i++) {
		if (!ch_rx_hz[i]) continue;
		if (ch_rx_hz[i] < 250000000u) { if (nv < 16) vhf[nv++] = i; }
		else { if (nu < 16) uhf[nu++] = i; }
	}
	int seq[32], ns = 0;
	int m = nv > nu ? nv : nu;
	for (int k = 0; k < m; k++) {
		if (k < nv) seq[ns++] = vhf[k];
		if (k < nu) seq[ns++] = uhf[k];
	}
	if (ns <= 1) return -1;
	for (int i = 0; i < ns; i++) {
		if (seq[i] == cur_idx) return seq[(i + 1) % ns];
	}
	return seq[0];
}

// ============================================================================
// 20. One-Tap "Come-To-Me" Live Homing Screen
// ============================================================================
static farm_homing_t hom_st;

void farm_homing_start(uint32_t target_id, uint32_t now_ms)
{
	if (!fcov_inited) farm_cov_init();
	uint8_t iv = (fstore.homing_iv_sec == 60) ? 60 : 30;
	memset(&hom_st, 0, sizeof hom_st);
	hom_st.active = 1;
	hom_st.iv_sec = iv;
	hom_st.target_id = target_id;
	hom_st.tgt_hdg16 = 0xFF;
	hom_st.last_fix_ms = now_ms;
	hom_st.ping_due = 1;	// fire immediate encrypted GPS ping on start
}

void farm_homing_stop(void)
{
	hom_st.active = 0;
	hom_st.ping_due = 0;
	hom_st.chime_due = 0;
}

int farm_homing_active(void) { return hom_st.active != 0; }

void farm_homing_set_iv(uint8_t sec)
{
	if (!fcov_inited) farm_cov_init();
	uint8_t v = (sec >= 45) ? 60 : 30;
	fstore.homing_iv_sec = v;
	hom_st.iv_sec = v;
	fstore_save_now();
}

uint8_t farm_homing_get_iv(void)
{
	if (!fcov_inited) farm_cov_init();
	return (fstore.homing_iv_sec == 60) ? 60 : 30;
}

void farm_homing_tick(uint32_t dt_ms)
{
	if (!hom_st.active) return;
	uint32_t iv_ms = (uint32_t)(hom_st.iv_sec ? hom_st.iv_sec : 30u) * 1000u;
	hom_st.ping_elapsed_ms += dt_ms;
	if (hom_st.ping_elapsed_ms >= iv_ms) {
		hom_st.ping_elapsed_ms = 0;
		hom_st.ping_due = 1;
	}
}

int farm_homing_take_ping(uint32_t *dst_out)
{
	if (!hom_st.active || !hom_st.ping_due || !hom_st.target_id) return 0;
	hom_st.ping_due = 0;
	if (dst_out) *dst_out = hom_st.target_id;
	return 1;
}

void farm_homing_force_ping(void)
{
	if (!hom_st.active) return;
	hom_st.ping_elapsed_ms = 0;
	hom_st.ping_due = 1;
}

int farm_homing_update_pos(uint32_t src_id, int32_t my_lat_e5, int32_t my_lon_e5,
                           int32_t tgt_lat_e5, int32_t tgt_lon_e5, uint8_t spd, uint8_t hdg16, uint32_t now_ms)
{
	if (!hom_st.active) return 0;
	if (FARM_IS_UV32_ID(hom_st.target_id) && FARM_IS_UV32_ID(src_id)) {
		hom_st.target_id = src_id;
	} else if (src_id != hom_st.target_id) return 0;
	hom_st.tgt_lat_e5 = tgt_lat_e5;
	hom_st.tgt_lon_e5 = tgt_lon_e5;
	hom_st.tgt_spd = spd;
	hom_st.tgt_hdg16 = hdg16;
	hom_st.last_fix_ms = now_ms;
	hom_st.has_fix = 1;
	if (my_lat_e5 != 0x7FFFFFFF && my_lon_e5 != 0x7FFFFFFF) {
		hom_st.dist_m = geo_metres_e5(my_lat_e5, my_lon_e5, tgt_lat_e5, tgt_lon_e5);
		hom_st.mi10 = (uint16_t)((hom_st.dist_m * 10u + 804u) / 1609u);
		hom_st.bearing_deg = (int16_t)geo_bearing_e5(my_lat_e5, my_lon_e5, tgt_lat_e5, tgt_lon_e5);
		if (hom_st.dist_m <= FARM_HOMING_ARRIVE_M) {
			if (!hom_st.arrived) { hom_st.arrived = 1; hom_st.chime_due = 1; }
		} else if (hom_st.dist_m > FARM_HOMING_REARM_M) {
			hom_st.arrived = 0;
		}
	}
	return 1;
}

int farm_homing_take_arrival_chime(void)
{
	if (!hom_st.chime_due) return 0;
	hom_st.chime_due = 0;
	return 1;
}

const farm_homing_t *farm_homing_state(void)
{
	if (!fcov_inited) farm_cov_init();
	if (!hom_st.iv_sec) hom_st.iv_sec = (fstore.homing_iv_sec == 60) ? 60 : 30;
	return &hom_st;
}

// ============================================================================
// 21. Farm Channel Table & Fleet Channel Move (WXQ)
// ============================================================================
const uint32_t farm_ch_hz[FARM_CH_N] = {
	146520000u,	// Slot 0 (VHF1)
	146550000u,	// Slot 1 (VHF2)
	446000000u,	// Slot 2 (UHF1)
	446050000u,	// Slot 3 (UHF2)
};
const char *const farm_ch_name[FARM_CH_N] = { "VHF1", "VHF2", "UHF1", "UHF2" };

int farm_freq_to_idx(uint32_t rx_hz)
{
	for (int i = 0; i < FARM_CH_N; i++) {
		uint32_t d = rx_hz > farm_ch_hz[i] ? rx_hz - farm_ch_hz[i] : farm_ch_hz[i] - rx_hz;
		if (d <= 1000u) return i;
	}
	return -1;
}

int farm_next_hop_ch_idx(int cur_ch_idx)
{
	switch (cur_ch_idx) {
	case 0: return 2;
	case 2: return 1;
	case 1: return 3;
	case 3: return 0;
	default: return 0;
	}
}

static farm_move_t mv_st;
static uint32_t mv_last_rx_src;
static uint8_t mv_last_rx_seq;
static uint8_t mv_last_rx_valid;

void farm_move_start(uint8_t target_idx, uint8_t seq)
{
	if (target_idx >= FARM_CH_N) return;
	memset(&mv_st, 0, sizeof mv_st);
	mv_st.active = 1;
	mv_st.target_idx = target_idx;
	mv_st.seq = seq;
	mv_st.tx_sent = 0;
	mv_st.ack_mask = 0;
	mv_st.elapsed_ms = 0;
	mv_st.next_tx_ms = 0;
}

void farm_move_cancel(void)
{
	mv_st.active = 0;
	mv_st.rx_pending = 0;
}

void farm_move_on_ack(uint32_t src_id, uint8_t seq, uint8_t target_idx)
{
	if ((!mv_st.active && !mv_st.done) || seq != mv_st.seq || target_idx != mv_st.target_idx) return;
	int fi = farm_fleet_is_member(src_id);
	if (fi >= 0 && fi < FARM_FLEET_N) mv_st.ack_mask |= (uint8_t)(1u << fi);
}

int farm_move_on_cmd(uint32_t src_id, uint8_t seq, uint8_t target_idx, int emcon)
{
	if (target_idx >= FARM_CH_N) return 0;
	if (mv_last_rx_valid && mv_last_rx_src == src_id && mv_last_rx_seq == seq) return 0;
	mv_last_rx_valid = 1;
	mv_last_rx_src = src_id;
	mv_last_rx_seq = seq;
	mv_st.rx_pending = 1;
	mv_st.rx_target_idx = target_idx;
	mv_st.rx_from_id = src_id;
	mv_st.rx_delay_ms = emcon ? 0u : FARM_MOVE_RX_DELAY_MS;
	return 1;
}

void farm_move_tick(uint32_t dt_ms, int *tx_due, uint8_t *tx_target, uint8_t *tx_seq, int *switch_due, uint8_t *sw_target)
{
	if (tx_due) *tx_due = 0;
	if (switch_due) *switch_due = 0;
	if (mv_st.active) {
		if (mv_st.tx_sent < FARM_MOVE_REPEATS) {
			if (mv_st.tx_sent == 0 || dt_ms >= mv_st.next_tx_ms) {
				mv_st.tx_sent++;
				mv_st.next_tx_ms = FARM_MOVE_REP_MS;
				if (tx_due) *tx_due = 1;
				if (tx_target) *tx_target = mv_st.target_idx;
				if (tx_seq) *tx_seq = mv_st.seq;
			} else {
				mv_st.next_tx_ms -= dt_ms;
			}
		}
		mv_st.elapsed_ms += dt_ms;
		if (mv_st.elapsed_ms >= FARM_MOVE_SWITCH_MS) {
			mv_st.active = 0;
			mv_st.done = 1;
			if (switch_due) *switch_due = 1;
			if (sw_target) *sw_target = mv_st.target_idx;
		}
	}
	if (mv_st.rx_pending) {
		if (dt_ms >= mv_st.rx_delay_ms) {
			mv_st.rx_pending = 0;
			mv_st.rx_delay_ms = 0;
			if (switch_due) *switch_due = 1;
			if (sw_target) *sw_target = mv_st.rx_target_idx;
		} else {
			mv_st.rx_delay_ms -= dt_ms;
		}
	}
}

const farm_move_t *farm_move_state(void) { return &mv_st; }

// ============================================================================
// 22. Speed Watch and Log
// ============================================================================
static farm_speed_t spd_st = { .armed = 1 };

void farm_speed_set_limit(uint8_t mph)
{
	if (!fcov_inited) farm_cov_init();
	fstore.speed_limit_mph = mph;
	spd_st.limit_mph = mph;
	spd_st.armed = 1;
	spd_st.over_ms = 0;
	spd_st.below_ms = 0;
	fstore_save_now();
}

uint8_t farm_speed_get_limit(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.speed_limit_mph;
}

void farm_speed_set_parent(uint32_t id)
{
	if (!fcov_inited) farm_cov_init();
	fstore.speed_parent_id = id;
	spd_st.parent_id = fstore.speed_parent_id;
	fstore_save_now();
}

uint32_t farm_speed_get_parent(void)
{
	if (!fcov_inited) farm_cov_init();
	if (!fstore.speed_parent_id) fstore.speed_parent_id = 0u;
	return fstore.speed_parent_id;
}

void farm_speed_reset_session(void)
{
	memset(&spd_st, 0, sizeof spd_st);
	spd_st.armed = 1;
	if (!fcov_inited) farm_cov_init();
	spd_st.limit_mph = fstore.speed_limit_mph;
	spd_st.parent_id = farm_speed_get_parent();
}

void farm_speed_tick(int has_gps, uint8_t spd_mph, int32_t lat_e5, int32_t lon_e5, uint8_t utc_h, uint8_t utc_m, uint32_t dt_ms)
{
	if (!fcov_inited) farm_cov_init();
	spd_st.limit_mph = fstore.speed_limit_mph;
	spd_st.parent_id = farm_speed_get_parent();
	if (!has_gps) {
		spd_st.cur_mph = 0;
		spd_st.over_ms = 0;
		return;
	}
	spd_st.cur_mph = spd_mph;
	if (!spd_st.max_valid || spd_mph > spd_st.max_mph) {
		spd_st.max_mph = spd_mph;
		spd_st.max_valid = 1;
		spd_st.max_lat_e5 = lat_e5;
		spd_st.max_lon_e5 = lon_e5;
		spd_st.max_h = utc_h;
		spd_st.max_m = utc_m;
	}
	if (!spd_st.limit_mph) {
		spd_st.over_ms = 0;
		spd_st.below_ms = 0;
		spd_st.armed = 1;
		return;
	}
	if (spd_st.armed) {
		if (spd_mph > spd_st.limit_mph) {
			spd_st.over_ms += dt_ms;
			if (spd_st.over_ms >= FARM_SPEED_HOLD_MS) {
				spd_st.armed = 0;
				spd_st.over_ms = 0;
				spd_st.below_ms = 0;
				spd_st.beep_due = 1;
				spd_st.alert_due = 1;
				spd_st.alert_mph = spd_mph;
			}
		} else {
			spd_st.over_ms = 0;
		}
	} else {
		uint8_t rearm_lim = spd_st.limit_mph > FARM_SPEED_HYST_MPH ? (uint8_t)(spd_st.limit_mph - FARM_SPEED_HYST_MPH) : 0u;
		if (spd_mph < rearm_lim) {
			spd_st.below_ms += dt_ms;
			if (spd_st.below_ms >= FARM_SPEED_REARM_MS) {
				spd_st.armed = 1;
				spd_st.below_ms = 0;
			}
		} else {
			spd_st.below_ms = 0;
		}
	}
}

int farm_speed_take_beep(void)
{
	if (!spd_st.beep_due) return 0;
	spd_st.beep_due = 0;
	return 1;
}

int farm_speed_take_alert(uint32_t *parent_out, uint8_t *mph_out)
{
	if (!spd_st.alert_due) return 0;
	spd_st.alert_due = 0;
	if (parent_out) *parent_out = spd_st.parent_id;
	if (mph_out) *mph_out = spd_st.alert_mph;
	return 1;
}

const farm_speed_t *farm_speed_state(void)
{
	if (!fcov_inited) farm_cov_init();
	spd_st.limit_mph = fstore.speed_limit_mph;
	spd_st.parent_id = farm_speed_get_parent();
	return &spd_st;
}

// ============================================================================
// 23. Range HOT / COLD + Firing Fan (WXR)
// ============================================================================
const uint16_t farm_range_dist_m[4] = { 402u, 805u, 1609u, 3219u };
const char *const farm_range_dist_lbl[4] = { "0.25 mi", "0.5 mi", "1.0 mi", "2.0 mi" };
const uint8_t farm_range_half_deg[3] = { 15u, 30u, 45u };

static farm_range_t rng_st = { .fan_dist_idx = 1, .fan_half_deg = 30 };

int farm_range_in_fan(int32_t shooter_lat, int32_t shooter_lon, uint16_t bearing_deg, uint16_t max_dist_m,
                      uint8_t half_deg, int32_t tgt_lat, int32_t tgt_lon, uint16_t *dist_m_out)
{
	uint32_t d = geo_metres_e5(shooter_lat, shooter_lon, tgt_lat, tgt_lon);
	if (dist_m_out) *dist_m_out = (uint16_t)(d > 65535u ? 65535u : d);
	if (d > (uint32_t)max_dist_m) return 0;
	if (d < 5u) return 1;
	int brg = geo_bearing_e5(shooter_lat, shooter_lon, tgt_lat, tgt_lon);
	int diff = brg - (int)(bearing_deg % 360u);
	if (diff < 0) diff = -diff;
	if (diff > 180) diff = 360 - diff;
	return diff <= (int)half_deg;
}

void farm_range_set_fan(uint16_t bearing_deg, uint8_t dist_idx, uint8_t half_deg)
{
	rng_st.fan_bearing = (uint16_t)(bearing_deg % 360u);
	rng_st.fan_dist_idx = dist_idx < 4 ? dist_idx : 1;
	rng_st.fan_half_deg = (half_deg == 15 || half_deg == 30 || half_deg == 45) ? half_deg : 30;
}

void farm_range_go_hot(uint32_t my_id, uint8_t seq, int has_gps, int32_t lat_e5, int32_t lon_e5)
{
	uint16_t fb = rng_st.fan_bearing;
	uint8_t fd = rng_st.fan_dist_idx;
	uint8_t fh = rng_st.fan_half_deg;
	memset(&rng_st, 0, sizeof rng_st);
	rng_st.hot = 1;
	rng_st.is_shooter = 1;
	rng_st.seq = seq;
	rng_st.shooter_id = my_id;
	rng_st.fan_bearing = fb;
	rng_st.fan_dist_idx = fd < 4 ? fd : 1;
	rng_st.fan_half_deg = (fh == 15 || fh == 30 || fh == 45) ? fh : 30;
	rng_st.has_gps = (uint8_t)(has_gps != 0);
	rng_st.shooter_lat_e5 = lat_e5;
	rng_st.shooter_lon_e5 = lon_e5;
	rng_st.recast_ms = FARM_RANGE_RECAST_MS;
}

void farm_range_go_cold(uint8_t seq)
{
	rng_st.hot = 0;
	rng_st.is_shooter = 0;
	rng_st.in_fan = 0;
	rng_st.intruder_active = 0;
	rng_st.seq = seq;
	rng_st.cold_rep_left = 1;
	rng_st.cold_rep_ms = 1500u;
	farm_act_add(0, FARM_ACT_RANGE, 0, 0, 0, 0, 0);
}

void farm_range_on_rx(uint32_t src_id, uint8_t seq, int is_hot, int has_gps, int32_t lat_e5, int32_t lon_e5,
                      uint16_t bearing_deg, uint8_t dist_idx, uint8_t half_deg)
{
	if (is_hot) {
		int is_new = (!rng_st.hot || rng_st.shooter_id != src_id || rng_st.seq != seq);
		rng_st.hot = 1;
		rng_st.is_shooter = 0;
		rng_st.shooter_id = src_id;
		rng_st.seq = seq;
		rng_st.since_rx_ms = 0;
		rng_st.fan_bearing = bearing_deg % 360u;
		rng_st.fan_dist_idx = dist_idx < 4 ? dist_idx : 1;
		rng_st.fan_half_deg = (half_deg == 15 || half_deg == 30 || half_deg == 45) ? half_deg : 30;
		rng_st.has_gps = (uint8_t)(has_gps != 0);
		rng_st.shooter_lat_e5 = lat_e5;
		rng_st.shooter_lon_e5 = lon_e5;
		if (is_new) {
			rng_st.acked_local = 0;
			rng_st.new_hot_beep = 1;
			farm_act_add(src_id, FARM_ACT_RANGE, 0, 0, 0, 0, 0);
		}
	} else {
		rng_st.hot = 0;
		rng_st.is_shooter = 0;
		rng_st.in_fan = 0;
		rng_st.intruder_active = 0;
		farm_act_add(src_id, FARM_ACT_RANGE, 0, 0, 0, 0, 0);
	}
}

void farm_range_on_ack(uint32_t src_id)
{
	if (rng_st.hot && rng_st.is_shooter) {
		int fi = farm_fleet_is_member(src_id);
		if (fi >= 0 && fi < FARM_FLEET_N) rng_st.ack_mask |= (uint8_t)(1u << fi);
	}
}

void farm_range_on_intruder(uint32_t src_id, uint16_t dist_m)
{
	if (rng_st.hot && rng_st.is_shooter) {
		rng_st.intruder_active = 1;
		rng_st.intruder_id = src_id;
		rng_st.intruder_dist_m = dist_m;
		farm_act_add(src_id, FARM_ACT_RANGE, 0, 0, 0, 0, 0);
	}
}

void farm_range_local_ack(void) { rng_st.acked_local = 1; }
void farm_range_dismiss_intruder(void) { rng_st.intruder_active = 0; }
int farm_range_take_hot_beep(void) { int r = rng_st.new_hot_beep; rng_st.new_hot_beep = 0; return r; }

void farm_range_tick(uint32_t dt_ms, int has_gps, int32_t my_lat_e5, int32_t my_lon_e5,
                     int *recast_hot_due, int *recast_cold_due, int *in_fan_tx_due)
{
	if (recast_hot_due) *recast_hot_due = 0;
	if (recast_cold_due) *recast_cold_due = 0;
	if (in_fan_tx_due) *in_fan_tx_due = 0;
	if (rng_st.cold_rep_left) {
		if (dt_ms >= rng_st.cold_rep_ms) {
			rng_st.cold_rep_left = 0; rng_st.cold_rep_ms = 0;
			if (recast_cold_due) *recast_cold_due = 1;
		} else rng_st.cold_rep_ms -= dt_ms;
	}
	if (!rng_st.hot) return;
	rng_st.since_rx_ms += dt_ms;
	if (rng_st.since_rx_ms >= FARM_RANGE_TIMEOUT_MS) {
		rng_st.hot = 0; rng_st.is_shooter = 0; rng_st.in_fan = 0; rng_st.intruder_active = 0;
		return;
	}
	if (rng_st.is_shooter) {
		if (dt_ms >= rng_st.recast_ms) {
			rng_st.recast_ms = FARM_RANGE_RECAST_MS;
			if (recast_hot_due) *recast_hot_due = 1;
		} else rng_st.recast_ms -= dt_ms;
		return;
	}
	if (rng_st.fan_tx_cool_ms > dt_ms) rng_st.fan_tx_cool_ms -= dt_ms;
	else rng_st.fan_tx_cool_ms = 0;
	if (rng_st.fan_chk_ms > dt_ms) { rng_st.fan_chk_ms -= dt_ms; return; }
	rng_st.fan_chk_ms = FARM_RANGE_FAN_CHK_MS;
	if (has_gps && rng_st.has_gps) {
		uint16_t dm = 0;
		int inf = farm_range_in_fan(rng_st.shooter_lat_e5, rng_st.shooter_lon_e5,
		                            rng_st.fan_bearing, farm_range_dist_m[rng_st.fan_dist_idx & 3u],
		                            rng_st.fan_half_deg, my_lat_e5, my_lon_e5, &dm);
		rng_st.in_fan = (uint8_t)inf;
		rng_st.in_fan_dist_m = dm;
		if (inf && rng_st.fan_tx_cool_ms == 0) {
			rng_st.fan_tx_cool_ms = 15000u;
			if (in_fan_tx_due) *in_fan_tx_due = 1;
		}
	} else {
		rng_st.in_fan = 0;
	}
}

// ---- 24. EMCON (Go Dark) — session-only, resets at power-on ----
static uint8_t emcon_on;
int farm_emcon_is_on(void) { return emcon_on != 0; }
void farm_emcon_set(int on) { emcon_on = (uint8_t)(on != 0); }

// ---- 25. GPS-Time Synced Channel Rotation (Feature F) ----
static farm_rot_t rot_st;

uint64_t farm_utc_epoch_s(int year_full, int month, int day, int hour, int minute, int second)
{
	if (year_full < 1970 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
	static const uint16_t mdays[12] = { 0, 31, 59, 90, 120, 150, 180, 211, 242, 272, 303, 334 };
	uint32_t y = (uint32_t)(year_full - 1970);
	uint32_t leaps = (uint32_t)(year_full - 1969) / 4u - (uint32_t)(year_full - 1901) / 100u + (uint32_t)(year_full - 1601) / 400u;
	uint32_t days = y * 365u + leaps + mdays[month - 1] + (uint32_t)(day - 1);
	if (month > 2 && ((year_full % 4 == 0 && year_full % 100 != 0) || year_full % 400 == 0)) days++;
	return (uint64_t)days * 86400ull + (uint64_t)hour * 3600ull + (uint64_t)minute * 60ull + (uint64_t)second;
}

uint8_t farm_rot_get_period(void) { if (!fcov_inited) farm_cov_init(); return fstore.rot_period_min; }

void farm_rot_set_period(uint8_t period_min)
{
	if (period_min != 0 && period_min != 5 && period_min != 10 && period_min != 15 && period_min != 30) period_min = 0;
	rot_st.period_min = period_min;
	rot_st.deferred = 0;
	if (fstore.rot_period_min != period_min) { fstore.rot_period_min = period_min; fstore_save_now(); }
}

const farm_rot_t *farm_rot_state(void) { return &rot_st; }

int farm_rot_tick(int on_farm_ch, int cur_ch_idx, int busy, int has_utc, uint64_t utc_s, uint8_t *hop_idx_out)
{
	rot_st.on_farm_ch = (uint8_t)(on_farm_ch != 0);
	rot_st.have_time = (uint8_t)(has_utc && utc_s > 1700000000ull);
	if (!rot_st.period_min || !on_farm_ch || !rot_st.have_time) {
		rot_st.rem_s = 0;
		return 0;
	}
	uint64_t per_s = (uint64_t)rot_st.period_min * 60ull;
	uint64_t slot = utc_s / per_s;
	uint64_t rem = per_s - (utc_s % per_s);
	rot_st.rem_s = (uint16_t)rem;
	uint8_t want = crypt_farm_rot_slot(slot) & 3u;
	rot_st.target_idx = want;
	rot_st.last_slot = slot;
	rot_st.slot_init = 1;
	if ((int)want == cur_ch_idx) {
		rot_st.deferred = 0;
		return 0;
	}
	if (busy) {
		rot_st.deferred = 1;
		return 0;
	}
	rot_st.deferred = 0;
	if (hop_idx_out) *hop_idx_out = want;
	return 1;
}

void farm_rot_disable_external(void)
{
	if (rot_st.period_min) farm_rot_set_period(0);
}

// ---- 26. 3-Bearing DF Fix (Feature H) ----
static farm_df_obs_t df_obs[FARM_DF_MAX];
static uint8_t df_cnt;
static uint8_t df_null;
static int df_cur_dbm = -130, df_pk_dbm = -130;

void farm_df_clear(void) { df_cnt = 0; }
int farm_df_count(void) { return df_cnt; }
const farm_df_obs_t *farm_df_obs(int idx) { return (idx >= 0 && idx < df_cnt) ? &df_obs[idx] : 0; }
void farm_df_set_null_mode(int on) { df_null = (uint8_t)(on != 0); }
int farm_df_null_mode(void) { return df_null != 0; }

void farm_df_note_rssi(int rssi_dbm)
{
	df_cur_dbm = rssi_dbm;
	if (rssi_dbm > df_pk_dbm) df_pk_dbm = rssi_dbm;
}
void farm_df_reset_peak(void) { df_pk_dbm = df_cur_dbm; }
int farm_df_cur_rssi(void) { return df_cur_dbm; }
int farm_df_peak_rssi(void) { return df_pk_dbm; }

int farm_df_add(int32_t lat_e5, int32_t lon_e5, uint16_t raw_bearing_deg)
{
	uint16_t b = (uint16_t)((raw_bearing_deg + (df_null ? 180u : 0u)) % 360u);
	int idx;
	if (df_cnt < FARM_DF_MAX) {
		idx = df_cnt++;
	} else {
		df_obs[0] = df_obs[1]; df_obs[1] = df_obs[2];
		idx = FARM_DF_MAX - 1;
	}
	df_obs[idx].lat_e5 = lat_e5;
	df_obs[idx].lon_e5 = lon_e5;
	df_obs[idx].bearing_deg = b;
	df_obs[idx].valid = 1;
	return df_cnt;
}

int farm_df_solve(const farm_df_obs_t *obs, int n, farm_df_res_t *out)
{
	if (!obs || !out || n < 2 || n > FARM_DF_MAX) return 0;
	memset(out, 0, sizeof *out);
	int32_t lat0 = obs[0].lat_e5, lon0 = obs[0].lon_e5;
	double coslat = m_cos((double)lat0 * 1e-5 * (M_PI_D / 180.0));
	if (coslat < 0.05) coslat = 0.05;
	const double m_per_e5 = 1.11195;

	double x[FARM_DF_MAX], y[FARM_DF_MAX], ux[FARM_DF_MAX], uy[FARM_DF_MAX];
	double a11 = 0, a12 = 0, a22 = 0, b1 = 0, b2 = 0;

	for (int i = 0; i < n; i++) {
		x[i] = (double)(obs[i].lon_e5 - lon0) * m_per_e5 * coslat;
		y[i] = (double)(obs[i].lat_e5 - lat0) * m_per_e5;
		double rad = (double)(obs[i].bearing_deg % 360u) * (M_PI_D / 180.0);
		ux[i] = m_sin(rad);
		uy[i] = m_cos(rad);
		double nx = uy[i], ny = -ux[i];
		double c = nx * x[i] + ny * y[i];
		a11 += nx * nx;
		a12 += nx * ny;
		a22 += ny * ny;
		b1 += nx * c;
		b2 += ny * c;
	}
	double det = a11 * a22 - a12 * a12;
	if (det < 1e-4) return 0;

	double px = (a22 * b1 - a12 * b2) / det;
	double py = (a11 * b2 - a12 * b1) / det;

	double ss = 0;
	int behind = 0;
	for (int i = 0; i < n; i++) {
		double dx = px - x[i], dy = py - y[i];
		double along = dx * ux[i] + dy * uy[i];
		if (along < 0.0) behind = 1;
		double perp = dx * uy[i] - dy * ux[i];
		ss += perp * perp;
	}
	double rms = m_sqrt(ss / (double)n);

	int best_ang = 0;
	for (int i = 0; i < n; i++) {
		for (int j = i + 1; j < n; j++) {
			int d = (int)obs[i].bearing_deg - (int)obs[j].bearing_deg;
			if (d < 0) d = -d;
			d %= 180;
			if (d > 90) d = 180 - d;
			if (d > best_ang) best_ang = d;
		}
	}

	out->lat_e5 = lat0 + (int32_t)(py / m_per_e5 + (py >= 0 ? 0.5 : -0.5));
	out->lon_e5 = lon0 + (int32_t)(px / (m_per_e5 * coslat) + (px >= 0 ? 0.5 : -0.5));
	out->rms_m = (uint32_t)(rms > 65535.0 ? 65535.0 : (rms + 0.5));
	out->min_angle_deg = (uint16_t)best_ang;
	out->shallow_warn = (uint8_t)(best_ang < 20);
	out->behind_warn = (uint8_t)behind;
	out->valid = 1;
	return 1;
}

const farm_range_t *farm_range_state(void) { return &rng_st; }

// ============================================================================
// 28. Farm Mesh (1.8-homestead18: multi-hop managed flooding for farm data)
// ============================================================================
typedef struct {
	uint32_t orig_src;
	uint32_t msg_id;
} mesh_dedup_t;

typedef struct {
	uint8_t active;
	uint32_t delay_ms;
	farm_mesh_tx_t tx;
} mesh_q_slot_t;

typedef struct {
	uint32_t dst;
	uint32_t msg_id;
	uint8_t used;
	uint8_t acked;
} mesh_ack_t;

static mesh_dedup_t mesh_dedup[FARM_MESH_DEDUP_N];
static uint8_t mesh_dedup_wr, mesh_dedup_cnt;
static mesh_q_slot_t mesh_q[FARM_MESH_Q_N];
static mesh_ack_t mesh_acks[FARM_MESH_ACK_N];
static uint8_t mesh_ack_wr;
static uint32_t mesh_relayed_cnt, mesh_cancelled_cnt, mesh_dedup_drops;
static uint32_t mesh_last_rcpt_dst, mesh_last_rcpt_id;
static uint8_t mesh_last_rcpt_ok;

void farm_mesh_reset(void)
{
	memset(mesh_dedup, 0, sizeof mesh_dedup);
	mesh_dedup_wr = 0; mesh_dedup_cnt = 0;
	memset(mesh_q, 0, sizeof mesh_q);
	memset(mesh_acks, 0, sizeof mesh_acks);
	mesh_ack_wr = 0;
	mesh_relayed_cnt = 0; mesh_cancelled_cnt = 0; mesh_dedup_drops = 0;
	mesh_last_rcpt_dst = 0; mesh_last_rcpt_id = 0; mesh_last_rcpt_ok = 0;
}

void farm_mesh_set_on(int on)
{
	if (!fcov_inited) farm_cov_init();
	uint8_t v = on ? 1u : 0u;
	if (fstore.mesh_on != v) { fstore.mesh_on = v; fstore_save_now(); }
	if (!v) memset(mesh_q, 0, sizeof mesh_q);
}

int farm_mesh_is_on(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.mesh_on != 0;
}

void farm_mesh_set_hops(uint8_t hops)
{
	if (!fcov_inited) farm_cov_init();
	if (hops < 1) hops = 1;
	if (hops > 4) hops = 4;
	if (fstore.mesh_hop_limit != hops) { fstore.mesh_hop_limit = hops; fstore_save_now(); }
}

uint8_t farm_mesh_get_hops(void)
{
	if (!fcov_inited) farm_cov_init();
	return (fstore.mesh_hop_limit >= 1 && fstore.mesh_hop_limit <= 4) ? fstore.mesh_hop_limit : 3u;
}

int farm_mesh_seen_or_add(uint32_t orig_src, uint32_t msg_id)
{
	if (!orig_src) return 1;
	for (uint8_t i = 0; i < mesh_dedup_cnt; i++) {
		if (mesh_dedup[i].orig_src == orig_src && mesh_dedup[i].msg_id == msg_id) {
			mesh_dedup_drops++;
			return 1;
		}
	}
	mesh_dedup[mesh_dedup_wr].orig_src = orig_src;
	mesh_dedup[mesh_dedup_wr].msg_id = msg_id;
	mesh_dedup_wr = (uint8_t)((mesh_dedup_wr + 1u) % FARM_MESH_DEDUP_N);
	if (mesh_dedup_cnt < FARM_MESH_DEDUP_N) mesh_dedup_cnt++;
	return 0;
}

void farm_mesh_on_heard_relay(uint32_t orig_src, uint32_t msg_id)
{
	for (int i = 0; i < FARM_MESH_Q_N; i++) {
		if (mesh_q[i].active && mesh_q[i].tx.orig_src == orig_src && mesh_q[i].tx.msg_id == msg_id) {
			mesh_q[i].active = 0;
			mesh_cancelled_cnt++;
		}
	}
}

int farm_mesh_enqueue_ex(uint32_t orig_src, uint32_t orig_dst, int is_group, uint32_t msg_id,
                         uint8_t hops_left, uint32_t relay_id, int is_distress, int is_duress,
                         const uint8_t *inner, uint8_t inner_len, uint32_t rand_seed)
{
	if (!farm_mesh_is_on() && !relay_id) return 0;
	if (!orig_src || !inner || !inner_len || inner_len > FARM_MESH_MAX_INNER) return 0;
	if (hops_left < 1) return 0;
	if (hops_left > 4) hops_left = 4;
	// EMCON suppresses relaying except for Distress and Duress
	if (farm_emcon_is_on() && !is_distress && !is_duress) return 0;
	// Don't queue duplicate
	for (int i = 0; i < FARM_MESH_Q_N; i++) {
		if (mesh_q[i].active && mesh_q[i].tx.orig_src == orig_src && mesh_q[i].tx.msg_id == msg_id)
			return 0;
	}
	int slot = -1;
	for (int i = 0; i < FARM_MESH_Q_N; i++) {
		if (!mesh_q[i].active) { slot = i; break; }
	}
	if (slot < 0) {
		// Evict a non-distress slot if this is distress/duress
		if (is_distress || is_duress) {
			for (int i = 0; i < FARM_MESH_Q_N; i++) {
				if (!mesh_q[i].tx.is_distress && !mesh_q[i].tx.is_duress) { slot = i; break; }
			}
		}
		if (slot < 0) return 0;
	}
	uint32_t mix = rand_seed ^ (orig_src * 2654435761u) ^ (msg_id * 2246822519u);
	mix ^= mix >> 16; mix *= 0x85EBCA6Bu; mix ^= mix >> 13;
	uint32_t backoff = 300u + (mix % 1201u);	// 300..1500 ms random backoff

	mesh_q[slot].active = 1;
	mesh_q[slot].delay_ms = backoff;
	mesh_q[slot].tx.orig_src = orig_src;
	mesh_q[slot].tx.orig_dst = orig_dst;
	mesh_q[slot].tx.msg_id = msg_id;
	mesh_q[slot].tx.relay_id = relay_id;
	mesh_q[slot].tx.is_group = (uint8_t)(is_group != 0);
	mesh_q[slot].tx.hops_left = hops_left;
	mesh_q[slot].tx.is_distress = (uint8_t)(is_distress != 0);
	mesh_q[slot].tx.is_duress = (uint8_t)(is_duress != 0);
	mesh_q[slot].tx.inner_len = inner_len;
	memcpy(mesh_q[slot].tx.inner, inner, inner_len);
	return 1;
}

int farm_mesh_enqueue(uint32_t orig_src, uint32_t orig_dst, int is_group, uint32_t msg_id,
                      uint8_t hops_left, int is_distress, int is_duress,
                      const uint8_t *inner, uint8_t inner_len, uint32_t rand_seed)
{
	return farm_mesh_enqueue_ex(orig_src, orig_dst, is_group, msg_id, hops_left, 0, is_distress, is_duress, inner, inner_len, rand_seed);
}

int farm_mesh_tick(uint32_t dt_ms, int channel_busy, farm_mesh_tx_t *out)
{
	if (!farm_mesh_is_on()) return 0;
	int ready = -1;
	for (int i = 0; i < FARM_MESH_Q_N; i++) {
		if (!mesh_q[i].active) continue;
		if (farm_emcon_is_on() && !mesh_q[i].tx.is_distress && !mesh_q[i].tx.is_duress) {
			mesh_q[i].active = 0;
			continue;
		}
		if (mesh_q[i].delay_ms > dt_ms) mesh_q[i].delay_ms -= dt_ms;
		else mesh_q[i].delay_ms = 0;
		if (mesh_q[i].delay_ms == 0 && ready < 0) ready = i;
	}
	if (ready < 0 || channel_busy) return 0;
	if (out) *out = mesh_q[ready].tx;
	uint8_t duress = mesh_q[ready].tx.is_duress;
	mesh_q[ready].active = 0;
	if (!duress) mesh_relayed_cnt++;	// Duress relay stays completely silent on UI
	return 1;
}

void farm_mesh_track_sent(uint32_t dst, uint32_t msg_id)
{
	if (!dst) return;
	mesh_acks[mesh_ack_wr].dst = dst;
	mesh_acks[mesh_ack_wr].msg_id = msg_id;
	mesh_acks[mesh_ack_wr].used = 1;
	mesh_acks[mesh_ack_wr].acked = 0;
	mesh_ack_wr = (uint8_t)((mesh_ack_wr + 1u) % FARM_MESH_ACK_N);
	mesh_last_rcpt_dst = dst;
	mesh_last_rcpt_id = msg_id;
	mesh_last_rcpt_ok = 0;
}

int farm_mesh_on_receipt_ex(uint32_t from_id, uint32_t msg_id, uint8_t via_slot, int8_t via_rssi)
{
	int hit = 0;
	for (int i = 0; i < FARM_MESH_ACK_N; i++) {
		if (mesh_acks[i].used && mesh_acks[i].dst == from_id && mesh_acks[i].msg_id == msg_id) {
			mesh_acks[i].acked = 1;
			if (mesh_last_rcpt_dst == from_id && mesh_last_rcpt_id == msg_id)
				mesh_last_rcpt_ok = 1;
			hit = 1;
			break;
		}
	}
	if (farm_rel_on_ack(from_id, msg_id, via_slot, via_rssi)) hit = 1;
	return hit;
}

int farm_mesh_on_receipt(uint32_t from_id, uint32_t msg_id)
{
	return farm_mesh_on_receipt_ex(from_id, msg_id, 0, 0);
}

void farm_mesh_info(farm_mesh_info_t *out)
{
	if (!out) return;
	memset(out, 0, sizeof *out);
	out->on = (uint8_t)farm_mesh_is_on();
	out->hop_limit = farm_mesh_get_hops();
	for (int i = 0; i < FARM_MESH_Q_N; i++)
		if (mesh_q[i].active && !mesh_q[i].tx.is_duress) out->queued++;
	out->relayed_cnt = mesh_relayed_cnt;
	out->cancelled_cnt = mesh_cancelled_cnt;
	out->dedup_drops = mesh_dedup_drops;
	out->last_rcpt_dst = mesh_last_rcpt_dst;
	out->last_rcpt_id = mesh_last_rcpt_id;
	out->last_rcpt_ok = mesh_last_rcpt_ok;
}

// ============================================================================
// 29. Voice Relay (1.8-homestead18: store-and-forward DMR voice, reuses replay_buf)
// ============================================================================
static uint8_t vr_state = FARM_VR_IDLE;
static uint32_t vr_dst, vr_orig_src, vr_hold_ms, vr_relayed_cnt;
static uint8_t vr_is_group, vr_last_clipped;
static uint16_t vr_tx_idx, vr_tx_total, vr_last_frames;

void farm_vrelay_reset(void)
{
	vr_state = FARM_VR_IDLE;
	vr_rec_freeze_first8 = 0;
	vr_clipped_cur = 0;
	vr_hold_ms = 0;
	vr_tx_idx = 0; vr_tx_total = 0;
	vr_dst = 0; vr_orig_src = 0; vr_is_group = 0;
	vr_last_clipped = 0; vr_last_frames = 0; vr_relayed_cnt = 0;
}

void farm_vrelay_set_on(int on)
{
	if (!fcov_inited) farm_cov_init();
	uint8_t v = on ? 1u : 0u;
	if (fstore.voice_relay_on != v) { fstore.voice_relay_on = v; fstore_save_now(); }
	if (!v) { vr_state = FARM_VR_IDLE; vr_rec_freeze_first8 = 0; }
}

int farm_vrelay_is_on(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.voice_relay_on != 0;
}

void farm_vrelay_on_call_start(uint32_t src_id, uint32_t dst_id, int is_group,
                               int is_encrypted, int is_relayed_marker, int on_farm_ch, uint32_t my_id)
{
	vr_rec_freeze_first8 = 0;
	vr_clipped_cur = 0;
	if (vr_state == FARM_VR_TX) return;
	vr_state = FARM_VR_IDLE;
	if (!farm_vrelay_is_on() || farm_emcon_is_on()) return;
	if (!on_farm_ch || !is_encrypted || is_relayed_marker) return;
	if (!src_id || src_id == my_id || (farm_fleet_is_member(src_id) < 0)) return;
	vr_state = FARM_VR_REC;
	vr_rec_freeze_first8 = 1;
	vr_orig_src = src_id;
	vr_dst = dst_id;
	vr_is_group = (uint8_t)(is_group != 0);
}

void farm_vrelay_on_call_end(void)
{
	vr_rec_freeze_first8 = 0;
	if (vr_state != FARM_VR_REC) return;
	if (!farm_vrelay_is_on() || farm_emcon_is_on() || replay_count < FARM_REPLAY_MIN_FRAMES) {
		vr_state = FARM_VR_IDLE;
		return;
	}
	vr_tx_total = replay_count;
	vr_tx_idx = 0;
	vr_last_clipped = vr_clipped_cur;
	vr_last_frames = replay_count;
	vr_hold_ms = FARM_VR_HOLDOFF_MS;
	vr_state = FARM_VR_HOLD;
}

int farm_vrelay_tick(uint32_t dt_ms, int channel_busy, farm_vrelay_job_t *job_out)
{
	if (vr_state != FARM_VR_HOLD) return 0;
	if (!farm_vrelay_is_on() || farm_emcon_is_on()) { vr_state = FARM_VR_IDLE; return 0; }
	if (vr_hold_ms > dt_ms) { vr_hold_ms -= dt_ms; return 0; }
	vr_hold_ms = 0;
	if (channel_busy) return 0;
	vr_state = FARM_VR_TX;
	vr_tx_idx = 0;
	if (job_out) {
		job_out->dst = vr_dst;
		job_out->orig_src = vr_orig_src;
		job_out->is_group = vr_is_group;
		job_out->frames = vr_tx_total;
		job_out->clipped = vr_last_clipped;
	}
	return 1;
}

int farm_vrelay_tx_next(uint8_t frame_out[9])
{
	if (vr_state != FARM_VR_TX || vr_tx_idx >= vr_tx_total || vr_tx_idx >= replay_count) return 0;
	uint32_t oldest = (replay_head + FARM_REPLAY_MAX_FRAMES - replay_count) % FARM_REPLAY_MAX_FRAMES;
	uint32_t pos = (oldest + vr_tx_idx) % FARM_REPLAY_MAX_FRAMES;
	if (frame_out) memcpy(frame_out, replay_buf[pos], 9);
	vr_tx_idx++;
	return 1;
}

void farm_vrelay_tx_done(void)
{
	if (vr_state == FARM_VR_TX) vr_relayed_cnt++;
	vr_state = FARM_VR_IDLE;
}

void farm_vrelay_info(farm_vrelay_info_t *out)
{
	if (!out) return;
	out->on = (uint8_t)farm_vrelay_is_on();
	out->state = vr_state;
	out->clipped = vr_last_clipped;
	out->last_frames = vr_last_frames;
	out->last_src = vr_orig_src;
	out->relayed_cnt = vr_relayed_cnt;
}

// ============================================================================
// 30. Fleet Go Dark (1.8-homestead18: WXG command + optional local-time Dark Window)
// ============================================================================
static farm_godark_t gd_st;
static uint32_t gd_rx_last_src;
static uint8_t gd_rx_last_seq, gd_rx_has_last;

void farm_godark_start(int go_light, int silent, uint8_t seq)
{
	gd_st.active = 1;
	gd_st.done = 0;
	gd_st.go_light = (uint8_t)(go_light != 0);
	gd_st.silent = (uint8_t)(silent != 0);
	gd_st.seq = seq;
	gd_st.tx_sent = 1;	// caller sends repeat #1 immediately
	gd_st.ack_mask = 0;
	gd_st.next_tx_ms = FARM_GD_REP_MS;
}

void farm_godark_cancel(void)
{
	gd_st.active = 0;
}

void farm_godark_tick(uint32_t dt_ms, int *tx_due, uint8_t *go_light_out, uint8_t *silent_out, uint8_t *seq_out)
{
	if (tx_due) *tx_due = 0;
	if (!gd_st.active) return;
	if (gd_st.tx_sent < FARM_GD_REPEATS) {
		if (gd_st.next_tx_ms > dt_ms) { gd_st.next_tx_ms -= dt_ms; return; }
		gd_st.tx_sent++;
		gd_st.next_tx_ms = FARM_GD_REP_MS;
		if (tx_due) *tx_due = 1;
		if (go_light_out) *go_light_out = gd_st.go_light;
		if (silent_out) *silent_out = gd_st.silent;
		if (seq_out) *seq_out = gd_st.seq;
		if (gd_st.tx_sent >= FARM_GD_REPEATS) {
			gd_st.active = 0;
			gd_st.done = 1;
		}
	} else {
		gd_st.active = 0;
		gd_st.done = 1;
	}
}

int farm_godark_on_cmd(uint32_t src_id, uint8_t seq, int go_light, int silent, int *want_ack_out)
{
	if (want_ack_out) *want_ack_out = 0;
	if ((farm_fleet_is_member(src_id) < 0)) return 0;
	if (gd_rx_has_last && gd_rx_last_src == src_id && gd_rx_last_seq == seq) return 0;
	gd_rx_has_last = 1;
	gd_rx_last_src = src_id;
	gd_rx_last_seq = seq;

	if (go_light) {
		gd_st.pending_emcon = 0;
		farm_emcon_set(0);
		if (!silent && want_ack_out) *want_ack_out = 1;
	} else {
		if (silent || farm_emcon_is_on()) {
			gd_st.pending_emcon = 0;
			farm_emcon_set(1);
		} else {
			// Send one tiny ACK, then immediately enter EMCON
			gd_st.pending_emcon = 1;
			if (want_ack_out) *want_ack_out = 1;
		}
	}
	return 1;
}

void farm_godark_after_ack_tx(void)
{
	if (gd_st.pending_emcon) {
		gd_st.pending_emcon = 0;
		farm_emcon_set(1);
	}
}

void farm_godark_on_ack(uint32_t src_id, uint8_t seq)
{
	if (!gd_st.active && !gd_st.done) return;
	if (seq != gd_st.seq) return;
	for (int i = 0; i < FARM_FLEET_N; i++) {
		if (farm_fleet_slot_id(i) == src_id) { gd_st.ack_mask |= (uint8_t)(1u << i); break; }
	}
}

void farm_dark_sched_set(int on, uint8_t start_hh, uint8_t end_hh)
{
	if (!fcov_inited) farm_cov_init();
	if (start_hh > 23) start_hh = 21;
	if (end_hh > 23) end_hh = 5;
	uint8_t v = on ? 1u : 0u;
	if (fstore.dark_sched_on != v || fstore.dark_start_hh != start_hh || fstore.dark_end_hh != end_hh) {
		fstore.dark_sched_on = v;
		fstore.dark_start_hh = start_hh;
		fstore.dark_end_hh = end_hh;
		fstore_save_now();
	}
	gd_st.sched_on = v;
	gd_st.sched_start_hh = start_hh;
	gd_st.sched_end_hh = end_hh;
}

void farm_dark_sched_get(uint8_t *on, uint8_t *start_hh, uint8_t *end_hh)
{
	if (!fcov_inited) farm_cov_init();
	if (on) *on = fstore.dark_sched_on;
	if (start_hh) *start_hh = fstore.dark_start_hh;
	if (end_hh) *end_hh = fstore.dark_end_hh;
}

void farm_dark_sched_tick(int has_time, int local_hour)
{
	if (!fcov_inited) farm_cov_init();
	gd_st.sched_on = fstore.dark_sched_on;
	gd_st.sched_start_hh = fstore.dark_start_hh;
	gd_st.sched_end_hh = fstore.dark_end_hh;
	if (!fstore.dark_sched_on || !has_time || local_hour < 0 || local_hour > 23) return;
	uint8_t s = fstore.dark_start_hh, e = fstore.dark_end_hh;
	int in_win;
	if (s == e) in_win = 0;
	else if (s < e) in_win = (local_hour >= s && local_hour < e);
	else in_win = (local_hour >= s || local_hour < e);	// overnight wrap (e.g. 21..5)
	if (in_win && !gd_st.sched_in_win) {
		gd_st.sched_in_win = 1;
		farm_emcon_set(1);
	} else if (!in_win && gd_st.sched_in_win) {
		gd_st.sched_in_win = 0;
		farm_emcon_set(0);
	}
}

const farm_godark_t *farm_godark_state(void)
{
	if (!fcov_inited) farm_cov_init();
	gd_st.sched_on = fstore.dark_sched_on;
	gd_st.sched_start_hh = fstore.dark_start_hh;
	gd_st.sched_end_hh = fstore.dark_end_hh;
	return &gd_st;
}

// ============================================================================
// 31. Key Rotation & Over-The-Air Rekey (1.8-homestead18: 4-slot keyring + WXK)
// ============================================================================
static uint8_t rk_state = FARM_RK_IDLE;
static uint8_t rk_session_id;
static uint8_t rk_target_mask;
static uint8_t rk_ack_mask;
static uint8_t rk_offer_round;
static uint8_t rk_offer_idx;
static uint32_t rk_tx_timer_ms;
static uint8_t rk_commit_reps;
static uint8_t rk_commit_armed;
static uint32_t rk_commit_rem_ms;

static void fmt_kcv_fp(const uint8_t key32[32], char out13[13])
{
	static const char hex[16] = "0123456789abcdef";
	uint8_t kcv[6];
	crypt_key_kcv(key32, kcv);
	for (int i = 0; i < 6; i++) {
		out13[i * 2] = hex[kcv[i] >> 4];
		out13[i * 2 + 1] = hex[kcv[i] & 0x0Fu];
	}
	out13[12] = 0;
}

static int grace_is_active(int has_utc, uint64_t utc_s)
{
	if (fstore.key_prev_slot >= FARM_KEY_SLOTS) return 0;
	if (!fstore.key_slots[fstore.key_prev_slot].used) return 0;
	if (!has_utc || !fstore.key_switch_utc_s) return 1;	// keep grace active until GPS UTC proves >24h
	if (utc_s < fstore.key_switch_utc_s) return 1;
	return (utc_s - fstore.key_switch_utc_s) < (uint64_t)FARM_KEY_GRACE_S;
}

static void key_push_to_crypt(int has_utc, uint64_t utc_s)
{
	uint8_t act = fstore.key_active_slot;
	if (act < FARM_KEY_SLOTS && fstore.key_slots[act].used) {
		crypt_set(PRIV_AES256, 0, fstore.key_slots[act].key_id, fstore.key_slots[act].key, 1);
	}
	if (grace_is_active(has_utc, utc_s)) {
		uint8_t pr = fstore.key_prev_slot;
		crypt_set_prev(fstore.key_slots[pr].key_id, fstore.key_slots[pr].key, 1);
	} else {
		crypt_set_prev(0, 0, 0);
	}
	if (fstore.rekey_staged.valid) {
		crypt_set_next(fstore.rekey_staged.new_kid, fstore.rekey_staged.key, 1);
	} else {
		crypt_set_next(0, 0, 0);
	}
}

void farm_key_boot_sync(uint8_t saved_type, uint8_t saved_kid, const uint8_t saved_key[32], uint64_t now_utc_s)
{
	if (!fcov_inited) farm_cov_init();
	int any_used = 0;
	for (int i = 0; i < FARM_KEY_SLOTS; i++) if (fstore.key_slots[i].used) any_used = 1;
	if (!any_used && saved_type == PRIV_AES256 && saved_key) {
		fstore.key_slots[0].used = 1;
		fstore.key_slots[0].key_id = saved_kid ? saved_kid : 1u;
		memcpy(fstore.key_slots[0].key, saved_key, 32);
		fstore.key_active_slot = 0;
		fstore.key_prev_slot = 0xFF;
		fstore_save_now();
	}
	rk_state = FARM_RK_IDLE;
	rk_commit_armed = 0;
	rk_commit_rem_ms = 0;
	key_push_to_crypt(now_utc_s != 0, now_utc_s);
}

void farm_key_apply_to_saved(uint8_t *saved_kid, uint8_t saved_key[32])
{
	if (!fcov_inited) farm_cov_init();
	uint8_t act = fstore.key_active_slot;
	if (act < FARM_KEY_SLOTS && fstore.key_slots[act].used) {
		if (saved_kid) *saved_kid = fstore.key_slots[act].key_id;
		if (saved_key) memcpy(saved_key, fstore.key_slots[act].key, 32);
	}
}

int farm_key_set_slot(uint8_t slot, uint8_t kid, const uint8_t key32[32])
{
	if (!fcov_inited) farm_cov_init();
	if (slot >= FARM_KEY_SLOTS || !kid || !key32) return 0;
	fstore.key_slots[slot].used = 1;
	fstore.key_slots[slot].key_id = kid;
	memcpy(fstore.key_slots[slot].key, key32, 32);
	fstore_save_now();
	return 1;
}

void farm_key_rot_set(uint16_t period_days, uint32_t now_utc_day)
{
	if (!fcov_inited) farm_cov_init();
	if (period_days != 0 && period_days != 7 && period_days != 14 && period_days != 30 && period_days != 90)
		period_days = 0;
	fstore.key_rot_period_days = period_days;
	if (period_days == 0) fstore.key_rot_next_day = 0;
	else if (now_utc_day > 0) fstore.key_rot_next_day = now_utc_day + (uint32_t)period_days;
	fstore_save_now();
}

uint16_t farm_key_rot_get(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.key_rot_period_days;
}

static int activate_slot(uint8_t new_slot, int has_utc, uint64_t utc_s)
{
	if (new_slot >= FARM_KEY_SLOTS || !fstore.key_slots[new_slot].used) return 0;
	if (new_slot != fstore.key_active_slot) {
		fstore.key_prev_slot = fstore.key_active_slot;
		fstore.key_active_slot = new_slot;
		fstore.key_switch_utc_s = has_utc ? (uint32_t)utc_s : 0u;
	}
	fstore_save_now();
	key_push_to_crypt(has_utc, utc_s);
	return 1;
}

int farm_key_rot_tick(int has_utc, uint64_t utc_s, int *switched_out)
{
	if (switched_out) *switched_out = 0;
	if (!fcov_inited) farm_cov_init();
	if (!has_utc || !utc_s) return 0;

	// Expire 24-hour grace-window RX key once elapsed
	if (fstore.key_prev_slot < FARM_KEY_SLOTS && !grace_is_active(1, utc_s)) {
		crypt_set_prev(0, 0, 0);
	}

	if (!fstore.key_rot_period_days) return 0;
	uint32_t today = (uint32_t)(utc_s / 86400u);
	if (!fstore.key_rot_next_day) {
		fstore.key_rot_next_day = today + (uint32_t)fstore.key_rot_period_days;
		fstore_save_now();
		return 0;
	}
	if (today < fstore.key_rot_next_day) return 0;

	// Find next populated slot
	uint8_t next = fstore.key_active_slot;
	for (int i = 1; i < FARM_KEY_SLOTS; i++) {
		uint8_t cand = (uint8_t)((fstore.key_active_slot + i) % FARM_KEY_SLOTS);
		if (fstore.key_slots[cand].used) { next = cand; break; }
	}
	while (fstore.key_rot_next_day <= today)
		fstore.key_rot_next_day += (uint32_t)fstore.key_rot_period_days;
	if (next == fstore.key_active_slot) {
		fstore_save_now();
		return 0;
	}
	activate_slot(next, 1, utc_s);
	if (switched_out) *switched_out = 1;
	return 1;
}

static int commit_staged_now(int has_utc, uint64_t utc_s)
{
	if (!fstore.rekey_staged.valid) return 0;
	uint8_t ns = fstore.rekey_staged.new_slot;
	if (ns >= FARM_KEY_SLOTS) return 0;
	fstore.key_slots[ns].used = 1;
	fstore.key_slots[ns].key_id = fstore.rekey_staged.new_kid;
	memcpy(fstore.key_slots[ns].key, fstore.rekey_staged.key, 32);
	memset(&fstore.rekey_staged, 0, sizeof fstore.rekey_staged);
	rk_commit_armed = 0;
	rk_commit_rem_ms = 0;
	activate_slot(ns, has_utc, utc_s);
	if (rk_state == FARM_RK_COMMITTING) rk_state = FARM_RK_DONE;
	return 1;
}

int farm_rekey_start(uint8_t target_mask, uint8_t new_slot, uint8_t new_kid, uint32_t entropy_mix, uint32_t my_id)
{
	if (!fcov_inited) farm_cov_init();
	if (new_slot >= FARM_KEY_SLOTS || !new_kid) return 0;
	target_mask &= 0x1Fu;
	if (!target_mask) return 0;

	uint8_t nk[32], kcv6[6];
	crypt_gen_key256(entropy_mix, nk);
	crypt_key_kcv(nk, kcv6);

	rk_session_id++;
	if (!rk_session_id) rk_session_id = 1;
	fstore.rekey_staged.valid = 1;
	fstore.rekey_staged.session_id = rk_session_id;
	fstore.rekey_staged.new_slot = new_slot;
	fstore.rekey_staged.new_kid = new_kid;
	memcpy(fstore.rekey_staged.kcv, kcv6, 3);
	memcpy(fstore.rekey_staged.key, nk, 32);
	fstore_save_now();
	crypt_set_next(new_kid, nk, 1);

	// Homestead: fleet slots are this radio's Private Call contacts, so only slots that hold one
	// (other than this radio itself) are targets; empty slots would otherwise never ACK.
	{
		uint8_t have = 0;
		for (int i = 0; i < FARM_FLEET_N; i++) {
			uint32_t sid = farm_fleet_slot_id(i);
			if (sid && sid != my_id) have |= (uint8_t)(1u << i);
		}
		target_mask &= have;
		if (!target_mask) { fstore.rekey_staged.valid = 0; fstore_save_now(); return 0; }
	}
	rk_target_mask = target_mask;
	rk_ack_mask = 0;
	rk_offer_round = 0;
	rk_offer_idx = 0;
	rk_tx_timer_ms = 0;
	rk_commit_reps = 0;
	rk_commit_armed = 0;
	rk_commit_rem_ms = 0;
	rk_state = FARM_RK_OFFERING;
	return 1;
}

void farm_rekey_abort(int *send_abort_out, uint8_t *sess_out)
{
	if (!fcov_inited) farm_cov_init();
	int was_active = (rk_state == FARM_RK_OFFERING || rk_state == FARM_RK_COMMITTING || fstore.rekey_staged.valid);
	uint8_t sid = fstore.rekey_staged.valid ? fstore.rekey_staged.session_id : rk_session_id;
	memset(&fstore.rekey_staged, 0, sizeof fstore.rekey_staged);
	fstore_save_now();
	crypt_set_next(0, 0, 0);
	rk_commit_armed = 0;
	rk_commit_rem_ms = 0;
	rk_state = FARM_RK_ABORTED;
	if (send_abort_out) *send_abort_out = was_active ? 1 : 0;
	if (sess_out) *sess_out = sid;
}

int farm_rekey_tick(uint32_t dt_ms, int has_utc, uint64_t utc_s, farm_rekey_tx_t *tx_out, int *switched_out)
{
	if (tx_out) memset(tx_out, 0, sizeof *tx_out);
	if (switched_out) *switched_out = 0;

	// Receiver or initiator commit countdown
	if (rk_commit_armed) {
		if (rk_commit_rem_ms > dt_ms) rk_commit_rem_ms -= dt_ms;
		else {
			rk_commit_rem_ms = 0;
			if (commit_staged_now(has_utc, utc_s)) {
				if (switched_out) *switched_out = 1;
			}
		}
	}

	if (rk_state == FARM_RK_OFFERING) {
		if (!fstore.rekey_staged.valid) { rk_state = FARM_RK_IDLE; return 0; }
		// All intended targets ACKed -> transition to COMMIT!
		if ((rk_ack_mask & rk_target_mask) == rk_target_mask) {
			rk_state = FARM_RK_COMMITTING;
			rk_commit_reps = 0;
			rk_tx_timer_ms = 0;
			rk_commit_armed = 1;
			rk_commit_rem_ms = 5000u;
		} else {
			if (rk_tx_timer_ms > dt_ms) { rk_tx_timer_ms -= dt_ms; return 0; }
			// Find next un-ACKed target in current round (up to 3 rounds)
			while (rk_offer_round < 3u) {
				while (rk_offer_idx < FARM_FLEET_N) {
					uint8_t bit = (uint8_t)(1u << rk_offer_idx);
					uint8_t idx = rk_offer_idx++;
					if ((rk_target_mask & bit) && !(rk_ack_mask & bit)) {
						if (tx_out) {
							tx_out->kind = FARM_RK_TX_OFFER;
							tx_out->dst = farm_fleet_slot_id(idx);
							tx_out->session_id = fstore.rekey_staged.session_id;
							tx_out->new_slot = fstore.rekey_staged.new_slot;
							tx_out->new_kid = fstore.rekey_staged.new_kid;
							memcpy(tx_out->kcv, fstore.rekey_staged.kcv, 3);
							memcpy(tx_out->new_key, fstore.rekey_staged.key, 32);
						}
						rk_tx_timer_ms = 1200u;
						return 1;
					}
				}
				rk_offer_round++;
				rk_offer_idx = 0;
			}
			// All 3 rounds sent and someone still missing: stay in OFFERING (no commit!), user sees who missed
			return 0;
		}
	}

	if (rk_state == FARM_RK_COMMITTING) {
		if (rk_commit_reps < 3u) {
			if (rk_tx_timer_ms > dt_ms) { rk_tx_timer_ms -= dt_ms; return 0; }
			rk_commit_reps++;
			rk_tx_timer_ms = 1200u;
			if (tx_out) {
				tx_out->kind = FARM_RK_TX_COMMIT;
				tx_out->dst = 0xFFFFFFu;
				tx_out->session_id = fstore.rekey_staged.session_id;
				tx_out->new_slot = fstore.rekey_staged.new_slot;
				tx_out->new_kid = fstore.rekey_staged.new_kid;
				uint32_t rem_s = (rk_commit_rem_ms + 999u) / 1000u;
				tx_out->delay_s = (uint8_t)(rem_s < 1u ? 1u : rem_s > 15u ? 15u : rem_s);
				memcpy(tx_out->kcv, fstore.rekey_staged.kcv, 3);
			}
			return 1;
		}
	}
	return 0;
}

int farm_rekey_on_offer(uint32_t src_id, uint8_t session_id, uint8_t new_slot, uint8_t new_kid,
                        const uint8_t kcv3[3], const uint8_t new_key[32])
{
	if (!fcov_inited) farm_cov_init();
	if ((farm_fleet_is_member(src_id) < 0)) return 0;
	if (new_slot >= FARM_KEY_SLOTS || !new_kid || !kcv3 || !new_key) return 0;
	uint8_t expect[6];
	crypt_key_kcv(new_key, expect);
	if (memcmp(expect, kcv3, 3) != 0) return 0;

	fstore.rekey_staged.valid = 1;
	fstore.rekey_staged.session_id = session_id;
	fstore.rekey_staged.new_slot = new_slot;
	fstore.rekey_staged.new_kid = new_kid;
	memcpy(fstore.rekey_staged.kcv, kcv3, 3);
	memcpy(fstore.rekey_staged.key, new_key, 32);
	fstore_save_now();
	// Register as candidate RX key for auto-adopt if COMMIT is missed (does NOT switch TX!)
	crypt_set_next(new_kid, new_key, 1);
	return 1;
}

int farm_rekey_on_offer_ack(uint32_t src_id, uint8_t session_id, const uint8_t kcv2[2])
{
	if (rk_state != FARM_RK_OFFERING || !fstore.rekey_staged.valid) return 0;
	if (session_id != fstore.rekey_staged.session_id) return 0;
	if (!kcv2 || kcv2[0] != fstore.rekey_staged.kcv[0] || kcv2[1] != fstore.rekey_staged.kcv[1]) return 0;
	for (int i = 0; i < FARM_FLEET_N; i++) {
		if (farm_fleet_slot_id(i) == src_id) {
			rk_ack_mask |= (uint8_t)(1u << i);
			return 1;
		}
	}
	return 0;
}

int farm_rekey_on_commit(uint32_t src_id, uint8_t session_id, uint8_t new_slot, uint8_t new_kid,
                         uint8_t delay_s, const uint8_t kcv3[3])
{
	if (!fcov_inited) farm_cov_init();
	if ((farm_fleet_is_member(src_id) < 0)) return 0;
	if (!fstore.rekey_staged.valid) return 0;
	if (fstore.rekey_staged.session_id != session_id ||
	    fstore.rekey_staged.new_slot != new_slot ||
	    fstore.rekey_staged.new_kid != new_kid ||
	    memcmp(fstore.rekey_staged.kcv, kcv3, 3) != 0) return 0;
	if (!rk_commit_armed) {
		rk_commit_armed = 1;
		rk_commit_rem_ms = (uint32_t)(delay_s < 1u ? 1u : delay_s > 30u ? 30u : delay_s) * 1000u;
	}
	return 1;
}

int farm_rekey_on_abort(uint32_t src_id, uint8_t session_id)
{
	if (!fcov_inited) farm_cov_init();
	if ((farm_fleet_is_member(src_id) < 0)) return 0;
	if (fstore.rekey_staged.valid && (session_id == 0 || fstore.rekey_staged.session_id == session_id)) {
		memset(&fstore.rekey_staged, 0, sizeof fstore.rekey_staged);
		fstore_save_now();
		crypt_set_next(0, 0, 0);
		rk_commit_armed = 0;
		rk_commit_rem_ms = 0;
		return 1;
	}
	return 0;
}

int farm_rekey_auto_adopt(uint64_t utc_s)
{
	if (!fcov_inited) farm_cov_init();
	if (!fstore.rekey_staged.valid) return 0;
	return commit_staged_now(utc_s != 0, utc_s);
}

void farm_rekey_info(farm_rekey_info_t *out, int has_utc, uint64_t utc_s)
{
	if (!out) return;
	if (!fcov_inited) farm_cov_init();
	memset(out, 0, sizeof *out);
	out->state = rk_state;
	out->session_id = rk_session_id;
	out->target_mask = rk_target_mask;
	out->ack_mask = rk_ack_mask;
	out->active_slot = fstore.key_active_slot;
	out->prev_slot = fstore.key_prev_slot;
	for (int i = 0; i < FARM_KEY_SLOTS; i++)
		if (fstore.key_slots[i].used) out->slot_used_mask |= (uint8_t)(1u << i);
	out->staged_valid = fstore.rekey_staged.valid;
	out->staged_slot = fstore.rekey_staged.new_slot;
	out->staged_kid = fstore.rekey_staged.new_kid;
	out->grace_active = (uint8_t)grace_is_active(has_utc, utc_s);
	out->rot_period_days = fstore.key_rot_period_days;
	out->rot_next_day = fstore.key_rot_next_day;
	out->commit_rem_ms = rk_commit_rem_ms;
	if (fstore.key_active_slot < FARM_KEY_SLOTS && fstore.key_slots[fstore.key_active_slot].used)
		fmt_kcv_fp(fstore.key_slots[fstore.key_active_slot].key, out->active_fp);
	else
		crypt_active_fp(out->active_fp);
	if (fstore.rekey_staged.valid)
		fmt_kcv_fp(fstore.rekey_staged.key, out->staged_fp);
}

// ============================================================================
// 32. Smart Relay Pick, Neighbor Table, Reach & Auto-Retry (1.8-homestead19)
// ============================================================================
static farm_nbr_t nbr_tab[FARM_FLEET_N];

typedef struct {
	uint8_t  active;
	uint8_t  state;
	uint8_t  tries;
	uint8_t  via_slot;
	int8_t   via_rssi;
	uint8_t  is_group;
	uint8_t  inner_len;
	uint8_t  pad;
	uint32_t dst;
	uint32_t msg_id;
	uint32_t relay_id;
	uint32_t next_tx_ms;
	uint8_t  inner[FARM_MESH_MAX_INNER];
} farm_rel_t;

static farm_rel_t rel_st;

void farm_nbr_reset(void)
{
	memset(nbr_tab, 0, sizeof nbr_tab);
	for (int i = 0; i < FARM_FLEET_N; i++) nbr_tab[i].id = farm_fleet_slot_id(i);
}

void farm_nbr_note_rx(uint32_t src_id, int rssi_dbm, uint8_t batt_pct, int is_parked, uint32_t now_ms)
{
	int slot = farm_fleet_is_member(src_id);
	if (slot < 0) return;
	if (!nbr_tab[slot].id) nbr_tab[slot].id = src_id;
	if (rssi_dbm < -127) rssi_dbm = -127;
	if (rssi_dbm > -1) rssi_dbm = -1;
	nbr_tab[slot].rssi_dbm = (int8_t)rssi_dbm;
	if (batt_pct > 0 && batt_pct <= 100) nbr_tab[slot].batt_pct = batt_pct;
	nbr_tab[slot].flags |= FARM_NBR_FLAG_VALID;
	if (is_parked >= 0) {
		nbr_tab[slot].flags &= (uint8_t)~(FARM_NBR_FLAG_PARKED | FARM_NBR_FLAG_BASE);
		if (is_parked == 1) nbr_tab[slot].flags |= FARM_NBR_FLAG_PARKED;
		else if (is_parked >= 2) nbr_tab[slot].flags |= (FARM_NBR_FLAG_PARKED | FARM_NBR_FLAG_BASE);
	}
	nbr_tab[slot].last_seen_ms = now_ms ? now_ms : 1u;
}

void farm_nbr_note_report(uint32_t src_id, uint8_t batt_pct, int is_parked, const int8_t peer_rssi[FARM_FLEET_N], uint32_t now_ms)
{
	int slot = farm_fleet_is_member(src_id);
	if (slot < 0) return;
	if (!nbr_tab[slot].id) nbr_tab[slot].id = src_id;
	if (batt_pct > 0 && batt_pct <= 100) nbr_tab[slot].batt_pct = batt_pct;
	nbr_tab[slot].flags |= FARM_NBR_FLAG_VALID;
	nbr_tab[slot].flags &= (uint8_t)~(FARM_NBR_FLAG_PARKED | FARM_NBR_FLAG_BASE);
	if (is_parked == 1) nbr_tab[slot].flags |= FARM_NBR_FLAG_PARKED;
	else if (is_parked >= 2) nbr_tab[slot].flags |= (FARM_NBR_FLAG_PARKED | FARM_NBR_FLAG_BASE);
	nbr_tab[slot].last_seen_ms = now_ms ? now_ms : 1u;
	if (peer_rssi) {
		for (int i = 0; i < FARM_FLEET_N; i++) nbr_tab[slot].peer_rssi[i] = peer_rssi[i];
	}
}

void farm_nbr_build_report(uint32_t now_ms, int8_t out_rssi[FARM_FLEET_N])
{
	if (!out_rssi) return;
	for (int i = 0; i < FARM_FLEET_N; i++) {
		if ((nbr_tab[i].flags & FARM_NBR_FLAG_VALID) && nbr_tab[i].rssi_dbm < 0 &&
		    (now_ms - nbr_tab[i].last_seen_ms) <= FARM_NBR_STALE_MS) {
			out_rssi[i] = nbr_tab[i].rssi_dbm;
		} else {
			out_rssi[i] = 0;
		}
	}
}

uint32_t farm_nbr_pick_relay(uint32_t my_id, uint32_t dst_id, uint32_t now_ms, int8_t *link_rssi_out)
{
	if (!fcov_inited) farm_cov_init();
	int dst_slot = farm_fleet_is_member(dst_id);
	if (dst_slot < 0) { if (link_rssi_out) *link_rssi_out = 0; return 0; }

	uint32_t best_id = 0;
	int best_score = -999;
	int8_t best_link = 0;

	for (int i = 0; i < FARM_FLEET_N; i++) {
		uint32_t cid = farm_fleet_slot_id(i);
		if (cid == my_id || cid == dst_id) continue;
		if (!farm_fleet_is_trusted(cid)) continue;
		const farm_nbr_t *n = &nbr_tab[i];
		if (!(n->flags & FARM_NBR_FLAG_VALID)) continue;
		if ((now_ms - n->last_seen_ms) > FARM_NBR_STALE_MS) continue;
		if (n->batt_pct > 0 && n->batt_pct < FARM_NBR_MIN_BATT) continue;
		int8_t r1 = n->rssi_dbm;
		int8_t r2 = n->peer_rssi[dst_slot];
		if (r1 >= 0 || r2 >= 0) continue;
		int8_t bottleneck = (r1 < r2) ? r1 : r2;
		int score = (int)bottleneck;
		if (n->flags & FARM_NBR_FLAG_BASE) score += FARM_NBR_BASE_BONUS;
		else if (n->flags & FARM_NBR_FLAG_PARKED) score += FARM_NBR_PARKED_BONUS;
		if (score > best_score) {
			best_score = score;
			best_id = cid;
			best_link = bottleneck;
		}
	}
	if (link_rssi_out) *link_rssi_out = best_link;
	return best_id;
}

void farm_nbr_reach(uint32_t my_id, int fleet_idx, uint32_t now_ms, farm_reach_t *out)
{
	if (!out) return;
	memset(out, 0, sizeof *out);
	if (!fcov_inited) farm_cov_init();
	if (fleet_idx < 0 || fleet_idx >= FARM_FLEET_N) { out->kind = FARM_REACH_UNREACH; return; }
	uint32_t tid = farm_fleet_slot_id(fleet_idx);
	out->untrusted = (uint8_t)!farm_fleet_is_trusted(tid);
	if (tid == my_id) { out->kind = FARM_REACH_ME; return; }

	const farm_nbr_t *n = &nbr_tab[fleet_idx];
	out->batt_pct = n->batt_pct;
	out->is_parked = (uint8_t)((n->flags & FARM_NBR_FLAG_BASE) ? 2u : (n->flags & FARM_NBR_FLAG_PARKED) ? 1u : 0u);
	if ((n->flags & FARM_NBR_FLAG_VALID) && n->rssi_dbm < 0 &&
	    (now_ms - n->last_seen_ms) <= FARM_NBR_STALE_MS) {
		out->kind = FARM_REACH_DIRECT;
		out->rssi_dbm = n->rssi_dbm;
		out->age_ms = now_ms - n->last_seen_ms;
		return;
	}
	int8_t via_rssi = 0;
	uint32_t rid = farm_nbr_pick_relay(my_id, tid, now_ms, &via_rssi);
	if (rid) {
		int rslot = farm_fleet_is_member(rid);
		out->kind = FARM_REACH_VIA;
		out->via_slot = (uint8_t)(rslot >= 0 ? rslot : 0);
		out->rssi_dbm = via_rssi;
		return;
	}
	out->kind = FARM_REACH_UNREACH;
	if (n->flags & FARM_NBR_FLAG_VALID) out->age_ms = now_ms - n->last_seen_ms;
}

const farm_nbr_t *farm_nbr_entry(int fleet_idx)
{
	if (fleet_idx < 0 || fleet_idx >= FARM_FLEET_N) return 0;
	return &nbr_tab[fleet_idx];
}

uint32_t farm_nbr_active_parked_relay(uint32_t now_ms)
{
	for (int i = 0; i < FARM_FLEET_N; i++) {
		if ((nbr_tab[i].flags & (FARM_NBR_FLAG_VALID | FARM_NBR_FLAG_PARKED)) == (FARM_NBR_FLAG_VALID | FARM_NBR_FLAG_PARKED) &&
		    (now_ms - nbr_tab[i].last_seen_ms) <= FARM_NBR_STALE_MS) {
			return farm_fleet_slot_id(i);
		}
	}
	return 0;
}

void farm_rel_reset(void)
{
	memset(&rel_st, 0, sizeof rel_st);
}

void farm_rel_start(uint32_t dst, uint32_t msg_id, int is_group, const uint8_t *inner, uint8_t inner_len, uint32_t now_ms)
{
	(void)now_ms;
	if (!dst || !inner || !inner_len || inner_len > FARM_MESH_MAX_INNER) return;
	memset(&rel_st, 0, sizeof rel_st);
	rel_st.active = 1;
	rel_st.state = FARM_REL_WAIT;
	rel_st.tries = 0;
	rel_st.dst = dst;
	rel_st.msg_id = msg_id;
	rel_st.is_group = (uint8_t)(is_group != 0);
	rel_st.inner_len = inner_len;
	memcpy(rel_st.inner, inner, inner_len);
	rel_st.next_tx_ms = 10000u;	// first retry after 10 s
}

int farm_rel_on_ack(uint32_t from_id, uint32_t msg_id, uint8_t via_slot, int8_t via_rssi)
{
	if (!rel_st.active && rel_st.state != FARM_REL_WAIT) return 0;
	if (rel_st.dst != from_id) return 0;
	if (msg_id && rel_st.msg_id && rel_st.msg_id != msg_id) return 0;
	rel_st.active = 0;
	rel_st.state = FARM_REL_DELIVERED;
	rel_st.via_slot = via_slot;
	if (via_rssi < 0) rel_st.via_rssi = via_rssi;
	return 1;
}

int farm_rel_tick(uint32_t dt_ms, uint32_t my_id, uint32_t now_ms, farm_mesh_tx_t *tx_out)
{
	if (!rel_st.active || rel_st.state != FARM_REL_WAIT) return 0;
	if (farm_emcon_is_on()) return 0;
	if (rel_st.next_tx_ms > dt_ms) { rel_st.next_tx_ms -= dt_ms; return 0; }
	rel_st.next_tx_ms = 0;
	if (rel_st.tries >= FARM_REL_MAX_TRIES) {
		rel_st.active = 0;
		rel_st.state = FARM_REL_FAILED;
		return 0;
	}
	rel_st.tries++;
	// Backoff schedule: 10s -> try1 -> 15s -> try2 -> 20s -> try3 -> 15s -> NOT DELIVERED
	rel_st.next_tx_ms = (rel_st.tries == 1u) ? 15000u : (rel_st.tries == 2u) ? 20000u : 15000u;
	int8_t via_rssi = 0;
	// Try Smart Relay Pick on tries 1..2; on try 3 fall back to managed flooding if directed failed
	uint32_t rid = (rel_st.tries < FARM_REL_MAX_TRIES) ? farm_nbr_pick_relay(my_id, rel_st.dst, now_ms, &via_rssi) : 0u;
	rel_st.relay_id = rid;
	rel_st.via_rssi = via_rssi;
	if (rid) {
		int rs = farm_fleet_is_member(rid);
		rel_st.via_slot = (uint8_t)(rs >= 0 ? (rs + 1) : 0);
	} else {
		rel_st.via_slot = 0;
	}
	if (tx_out) {
		memset(tx_out, 0, sizeof *tx_out);
		tx_out->orig_src = my_id;
		tx_out->orig_dst = rel_st.dst;
		tx_out->msg_id = rel_st.msg_id;
		tx_out->relay_id = rid;
		tx_out->is_group = rel_st.is_group;
		tx_out->hops_left = farm_mesh_get_hops();
		tx_out->inner_len = rel_st.inner_len;
		memcpy(tx_out->inner, rel_st.inner, rel_st.inner_len);
	}
	return 1;
}

void farm_rel_status(farm_rel_status_t *out)
{
	if (!out) return;
	out->state = rel_st.state;
	out->tries = rel_st.tries;
	out->via_slot = rel_st.via_slot;
	out->via_rssi = rel_st.via_rssi;
	out->dst = rel_st.dst;
	out->msg_id = rel_st.msg_id;
	out->relay_id = rel_st.relay_id;
}

// ============================================================================
// 33. Parked Relay Mode (1.8-homestead19)
// ============================================================================
#define PARK_VHIST_N 6
static farm_parked_t park_st;
static uint8_t park_prompt_dismissed;
static int32_t park_anchor_lat, park_anchor_lon;
static uint8_t park_has_anchor;
static uint16_t park_vhist[PARK_VHIST_N];
static uint32_t park_vtime[PARK_VHIST_N];
static uint8_t park_vn;
static uint16_t park_ext_base_mv;
static uint32_t park_last_tx_ms;
static uint32_t park_duty_tx_ms, park_duty_win_ms;
static uint32_t park_wake_ms;

void farm_parked_reset(void)
{
	memset(&park_st, 0, sizeof park_st);
	if (!fcov_inited) farm_cov_init();
	park_st.mode = fstore.parked_mode;
	park_prompt_dismissed = 0;
	park_has_anchor = 0;
	park_vn = 0;
	park_ext_base_mv = 0;
	park_last_tx_ms = 0;
	park_duty_tx_ms = 0;
	park_duty_win_ms = 0;
	park_wake_ms = 0;
}

void farm_parked_set_mode(uint8_t mode)
{
	if (!fcov_inited) farm_cov_init();
	if (mode > FARM_PARK_BASE) mode = FARM_PARK_ASK;
	uint8_t prev = fstore.parked_mode;
	fstore.parked_mode = mode;
	park_st.mode = mode;
	fstore_save_now();
	if (mode == FARM_PARK_BASE) {
		// Immediately activate permanent Base relay (no GPS or ext-power required)
		if (park_st.state != FARM_PARK_ST_ACTIVE) {
			park_st.saved_mesh = (uint8_t)farm_mesh_is_on();
			park_st.saved_vrelay = (uint8_t)farm_vrelay_is_on();
		}
		park_st.state = FARM_PARK_ST_ACTIVE;
		park_st.is_base = 1;
		park_st.manual_post = 1;
		park_st.screen_off = 0;	// Base uses dim always-available status screen, not hard-off
		park_st.exit_confirm = 0;
		park_st.tx_pwr = fstore.parked_tx_pwr <= 2 ? fstore.parked_tx_pwr : 1;
		if (!farm_mesh_is_on()) farm_mesh_set_on(1);
		if (!farm_vrelay_is_on()) farm_vrelay_set_on(1);
	} else if (prev == FARM_PARK_BASE && park_st.is_base) {
		park_st.is_base = 0;
		park_st.exit_confirm = 0;
		park_st.state = FARM_PARK_ST_IDLE;
		farm_mesh_set_on(park_st.saved_mesh);
		farm_vrelay_set_on(park_st.saved_vrelay);
	}
}

uint8_t farm_parked_get_mode(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.parked_mode <= FARM_PARK_BASE ? fstore.parked_mode : FARM_PARK_ASK;
}

void farm_parked_set_tx_pwr(uint8_t pwr)
{
	if (!fcov_inited) farm_cov_init();
	if (pwr > 2) pwr = 1;
	fstore.parked_tx_pwr = pwr;
	park_st.tx_pwr = pwr;
	fstore_save_now();
}

uint8_t farm_parked_get_tx_pwr(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.parked_tx_pwr <= 2 ? fstore.parked_tx_pwr : 1;
}

// ---- 1.8-homestead19d: base fixed-position fallback and stuck-PTT detector settings (FCV6 pad6, same layout) ----
int farm_fixed_pos_on(void) { if (!fcov_inited) farm_cov_init(); return (fstore.pad6 & 1u) != 0; }
void farm_fixed_pos_set(int on)
{
	if (!fcov_inited) farm_cov_init();
	fstore.pad6 = (uint8_t)(on ? (fstore.pad6 | 1u) : (fstore.pad6 & ~1u));
	fstore_save_now();
}
int farm_fixed_pos_apply(int has_fix, int32_t *lat_e5, int32_t *lon_e5)
{
	if (has_fix || !farm_fixed_pos_on()) return 0;
	const farm_wp_t *w = &fstore.wp[0];		// waypoint slot 0 = Home
	if (!w->valid || (!w->lat_e5 && !w->lon_e5)) return 0;
	if (w->lat_e5 < -9000000 || w->lat_e5 > 9000000 || w->lon_e5 < -18000000 || w->lon_e5 > 18000000) return 0;
	if (lat_e5) *lat_e5 = w->lat_e5;
	if (lon_e5) *lon_e5 = w->lon_e5;
	return 1;
}
int farm_stuck_ptt_on(void) { if (!fcov_inited) farm_cov_init(); return (fstore.pad6 & 2u) == 0; }
void farm_stuck_ptt_set(int on)
{
	if (!fcov_inited) farm_cov_init();
	fstore.pad6 = (uint8_t)(on ? (fstore.pad6 & ~2u) : (fstore.pad6 | 2u));
	fstore_save_now();
}

int farm_mc_opts(void) { if (!fcov_inited) farm_cov_init(); return fstore.pad6 & 0x0Cu; }
void farm_mc_opts_set(int opts)
{
	if (!fcov_inited) farm_cov_init();
	fstore.pad6 = (uint8_t)((fstore.pad6 & ~0x0Cu) | ((unsigned)opts & 0x0Cu));
	fstore_save_now();
}

int farm_check_opts(void) { if (!fcov_inited) farm_cov_init(); return fstore.pad6 & 0x30u; }
void farm_check_toggle(int bit)
{
	if (!fcov_inited) farm_cov_init();
	fstore.pad6 ^= (uint8_t)(bit & 0x30u);
	fstore_save_now();
}

int farm_parked_is_base(void)
{
	return park_st.state == FARM_PARK_ST_ACTIVE && park_st.is_base != 0;
}

int farm_parked_role_code(void)
{
	if (park_st.state != FARM_PARK_ST_ACTIVE) return 0;
	return park_st.is_base ? 2 : 1;
}

void farm_parked_base_exit_request(void)
{
	if (park_st.state == FARM_PARK_ST_ACTIVE && park_st.is_base) park_st.exit_confirm = 1;
}

void farm_parked_base_exit_confirm(int confirm, int *beacon_due_out)
{
	if (!park_st.is_base) return;
	park_st.exit_confirm = 0;
	if (confirm) {
		// Exiting Base mode persists mode back to Ask so reboot doesn't re-enter Base
		fstore.parked_mode = FARM_PARK_ASK;
		fstore_save_now();
		park_st.mode = FARM_PARK_ASK;
		park_st.is_base = 0;
		park_st.state = FARM_PARK_ST_IDLE;
		park_st.manual_post = 0;
		park_st.screen_off = 0;
		farm_mesh_set_on(park_st.saved_mesh);
		farm_vrelay_set_on(park_st.saved_vrelay);
		if (beacon_due_out) *beacon_due_out = 1;
	}
}

static void park_enter_active(int manual, int *beacon_due_out, int *screen_off_req_out)
{
	if (park_st.state == FARM_PARK_ST_ACTIVE) return;
	// Save prior settings in RAM only (do NOT permanently overwrite codeplug)
	park_st.saved_mesh = (uint8_t)farm_mesh_is_on();
	park_st.saved_vrelay = (uint8_t)farm_vrelay_is_on();
	park_st.manual_post = (uint8_t)(manual != 0);
	park_st.state = FARM_PARK_ST_ACTIVE;
	park_st.screen_off = 1;
	park_st.duty_drop_mid = 0;
	park_st.duty_pct = 0;
	park_duty_tx_ms = 0;
	park_duty_win_ms = 0;
	park_wake_ms = 0;
	// Enable Mesh + Voice Relay in RAM (without clobbering flash defaults unnecessarily, use API then restore on exit)
	if (!park_st.saved_mesh) farm_mesh_set_on(1);
	if (!park_st.saved_vrelay) farm_vrelay_set_on(1);
	if (beacon_due_out) *beacon_due_out = 1;
	if (screen_off_req_out) *screen_off_req_out = 1;
}

static void park_leave_active(int *beacon_due_out)
{
	if (park_st.state == FARM_PARK_ST_IDLE) return;
	int was_active = (park_st.state == FARM_PARK_ST_ACTIVE);
	park_st.state = FARM_PARK_ST_IDLE;
	park_st.manual_post = 0;
	park_st.screen_off = 0;
	park_st.prompt_rem_ms = 0;
	park_st.duty_drop_mid = 0;
	park_st.duty_pct = 0;
	if (was_active) {
		farm_mesh_set_on(park_st.saved_mesh);
		farm_vrelay_set_on(park_st.saved_vrelay);
		if (beacon_due_out) *beacon_due_out = 1;
	}
}

void farm_parked_note_batt(uint16_t mv, int is_txing, uint32_t now_ms)
{
	if (is_txing) { park_last_tx_ms = now_ms ? now_ms : 1u; return; }
	if (mv < 5000u || mv > 11000u) return;
	if (park_last_tx_ms && (now_ms - park_last_tx_ms) < 10000u) return;	// skip post-TX sag recovery
	park_st.last_mv = mv;

	if (park_vn < PARK_VHIST_N) {
		park_vhist[park_vn] = mv;
		park_vtime[park_vn] = now_ms;
		park_vn++;
	} else {
		memmove(&park_vhist[0], &park_vhist[1], (PARK_VHIST_N - 1) * sizeof park_vhist[0]);
		memmove(&park_vtime[0], &park_vtime[1], (PARK_VHIST_N - 1) * sizeof park_vtime[0]);
		park_vhist[PARK_VHIST_N - 1] = mv;
		park_vtime[PARK_VHIST_N - 1] = now_ms;
	}

	if (park_st.ext_pwr) {
		// Unplug check: rapid drop >= 60 mV from baseline OR below 7950 mV
		if (mv < 7950u || (park_ext_base_mv > mv && (uint32_t)(park_ext_base_mv - mv) >= 60u)) {
			park_st.ext_pwr = 0;
			park_ext_base_mv = 0;
			park_prompt_dismissed = 0;
		} else if (mv > park_ext_base_mv) {
			park_ext_base_mv = mv;
		}
		return;
	}

	if (park_vn >= 3) {
		uint16_t oldest = park_vhist[0], newest = park_vhist[park_vn - 1];
		uint32_t span = park_vtime[park_vn - 1] - park_vtime[0];
		uint16_t vmin = oldest, vmax = oldest;
		for (uint8_t i = 1; i < park_vn; i++) {
			if (park_vhist[i] < vmin) vmin = park_vhist[i];
			if (park_vhist[i] > vmax) vmax = park_vhist[i];
		}
		// 1. Held >= 8200 mV with minimal drop over >= 30 s (eliminator or full charger)
		if (newest >= 8200u && vmin >= 8185u && span >= 30000u && (uint32_t)(vmax - vmin) <= 25u) {
			park_st.ext_pwr = 1; park_ext_base_mv = newest;
		}
		// 2. Actively rising >= +50 mV while idle over >= 30 s (charging partial pack)
		else if (newest >= oldest + 50u && span >= 30000u) {
			park_st.ext_pwr = 1; park_ext_base_mv = newest;
		}
		// 3. Flat >= 8050 mV over >= 120 s (regulated 8.1-8.2V battery eliminator)
		else if (newest >= 8050u && vmin >= 8040u && span >= 120000u && (uint32_t)(vmax - vmin) <= 15u) {
			park_st.ext_pwr = 1; park_ext_base_mv = newest;
		}
	}
}

void farm_parked_note_relay_tx(uint32_t tx_dur_ms)
{
	if (park_st.state != FARM_PARK_ST_ACTIVE) return;
	park_duty_tx_ms += tx_dur_ms;
	if (park_duty_win_ms < 60000u) park_duty_win_ms = 60000u;
	uint32_t pct = (park_duty_tx_ms * 100u) / park_duty_win_ms;
	if (pct > 100u) pct = 100u;
	park_st.duty_pct = (uint8_t)pct;
	if (pct >= 30u || park_duty_tx_ms >= 25000u) park_st.duty_drop_mid = 1;
}

int farm_parked_relay_power(int base_power)
{
	if (park_st.state != FARM_PARK_ST_ACTIVE) return base_power;
	if (park_st.is_base) {
		int p = (int)(fstore.parked_tx_pwr <= 2 ? fstore.parked_tx_pwr : 1);
		if (park_st.duty_drop_mid && p > 0) p--;	// step down 1 level under high thermal/duty load
		return p;
	}
	return park_st.duty_drop_mid ? 1 : 2;	// Parked: High (2), or Mid (1) under thermal/duty guard
}

int farm_parked_is_active(void) { return park_st.state == FARM_PARK_ST_ACTIVE; }
int farm_parked_is_prompting(void) { return park_st.state == FARM_PARK_ST_PROMPT; }
int farm_parked_is_locked(void) { return park_st.state == FARM_PARK_ST_ACTIVE && park_st.screen_off; }

int farm_parked_manual_toggle(int gps_fix, uint8_t speed_mph, int force_override, int *beacon_due_out)
{
	if (park_st.state == FARM_PARK_ST_ACTIVE) {
		park_leave_active(beacon_due_out);
		return 0;	// turned OFF
	}
	if (gps_fix && speed_mph >= FARM_PARK_MOVE_MPH && !force_override) {
		return -1;	// moving — require override
	}
	park_enter_active(1, beacon_due_out, 0);
	return 1;		// turned ON
}

void farm_parked_prompt_answer(int accept, int *beacon_due_out)
{
	if (park_st.state != FARM_PARK_ST_PROMPT) return;
	if (accept) {
		park_enter_active(0, beacon_due_out, 0);
	} else {
		park_st.state = FARM_PARK_ST_IDLE;
		park_st.prompt_rem_ms = 0;
		park_prompt_dismissed = 1;
	}
}

void farm_parked_exit(int *beacon_due_out)
{
	park_prompt_dismissed = 1;
	park_leave_active(beacon_due_out);
}

void farm_parked_wake_screen(void)
{
	if (park_st.state == FARM_PARK_ST_ACTIVE) {
		park_st.screen_off = 0;
		park_wake_ms = 8000u;	// re-blank after 8 s idle
	}
}

void farm_parked_tick(uint32_t dt_ms, int gps_fix, int32_t lat_e5, int32_t lon_e5, uint8_t speed_mph,
                      int *beacon_due_out, int *screen_off_req_out)
{
	if (!fcov_inited) farm_cov_init();
	park_st.mode = fstore.parked_mode;
	park_st.tx_pwr = fstore.parked_tx_pwr <= 2 ? fstore.parked_tx_pwr : 1;
	if (beacon_due_out) *beacon_due_out = 0;
	if (screen_off_req_out) *screen_off_req_out = 0;

	// Permanent Base mode: auto-enter on boot/tick (persists across reboot, no GPS/ext-power needed)
	if (park_st.mode == FARM_PARK_BASE && park_st.state != FARM_PARK_ST_ACTIVE) {
		park_st.saved_mesh = (uint8_t)farm_mesh_is_on();
		park_st.saved_vrelay = (uint8_t)farm_vrelay_is_on();
		park_st.state = FARM_PARK_ST_ACTIVE;
		park_st.is_base = 1;
		park_st.manual_post = 1;
		park_st.screen_off = 0;
		park_st.exit_confirm = 0;
		if (!farm_mesh_is_on()) farm_mesh_set_on(1);
		if (!farm_vrelay_is_on()) farm_vrelay_set_on(1);
		if (beacon_due_out) *beacon_due_out = 1;
	}

	// Update GPS stationary tracker
	if (gps_fix) {
		if (!park_has_anchor) {
			park_anchor_lat = lat_e5; park_anchor_lon = lon_e5;
			park_has_anchor = 1; park_st.stat_ms = 0; park_st.stationary = 0;
		} else {
			uint32_t dist = geo_metres_e5(park_anchor_lat, park_anchor_lon, lat_e5, lon_e5);
			if (speed_mph >= FARM_PARK_MOVE_MPH || dist > 40u) {
				// Moved! Reset anchor and release Parked Relay if active
				park_anchor_lat = lat_e5; park_anchor_lon = lon_e5;
				park_st.stat_ms = 0;
				park_st.stationary = 0;
				park_prompt_dismissed = 0;
				if (park_st.state != FARM_PARK_ST_IDLE && !park_st.is_base) {
					park_leave_active(beacon_due_out);
				}
			} else if (dist <= FARM_PARK_STAT_M) {
				if (park_st.stat_ms < FARM_PARK_STAT_MS) {
					park_st.stat_ms += dt_ms;
					if (park_st.stat_ms >= FARM_PARK_STAT_MS) {
						park_st.stat_ms = FARM_PARK_STAT_MS;
						park_st.stationary = 1;
					}
				}
			} else {
				// Slight drift 20..40m: re-anchor without immediate release
				park_anchor_lat = lat_e5; park_anchor_lon = lon_e5;
				park_st.stat_ms = 0;
				park_st.stationary = 0;
			}
		}
	}

	// Active state maintenance
	if (park_st.state == FARM_PARK_ST_ACTIVE) {
		// Auto-triggered relay releases on unplug (Base mode never auto-releases)
		if (!park_st.is_base && !park_st.manual_post && !park_st.ext_pwr) {
			park_leave_active(beacon_due_out);
			return;
		}
		// Decay thermal/duty rolling window (60 s window)
		park_duty_win_ms += dt_ms;
		if (park_duty_win_ms > 60000u) {
			uint32_t over = park_duty_win_ms - 60000u;
			park_duty_win_ms = 60000u;
			park_duty_tx_ms = (park_duty_tx_ms > over) ? (park_duty_tx_ms - over) : 0u;
			uint32_t pct = (park_duty_tx_ms * 100u) / 60000u;
			park_st.duty_pct = (uint8_t)(pct > 100u ? 100u : pct);
			if (pct < 15u) park_st.duty_drop_mid = 0;
		}
		// Re-blank screen after wake timeout (Base mode keeps dim status screen, never hard-off)
		if (!park_st.is_base && !park_st.screen_off && park_wake_ms) {
			if (park_wake_ms > dt_ms) park_wake_ms -= dt_ms;
			else {
				park_wake_ms = 0;
				park_st.screen_off = 1;
				if (screen_off_req_out) *screen_off_req_out = 1;
			}
		}
		return;
	}

	// Prompt countdown (auto-accept after 10 s)
	if (park_st.state == FARM_PARK_ST_PROMPT) {
		if (!park_st.ext_pwr || !park_st.stationary || park_st.mode == FARM_PARK_OFF) {
			park_st.state = FARM_PARK_ST_IDLE;
			park_st.prompt_rem_ms = 0;
			return;
		}
		if (park_st.prompt_rem_ms > dt_ms) {
			park_st.prompt_rem_ms -= dt_ms;
		} else {
			park_st.prompt_rem_ms = 0;
			park_enter_active(0, beacon_due_out, screen_off_req_out);
		}
		return;
	}

	// Idle -> check auto trigger
	if (park_st.mode != FARM_PARK_OFF && park_st.stationary && park_st.ext_pwr && !park_prompt_dismissed) {
		if (park_st.mode == FARM_PARK_AUTO) {
			park_enter_active(0, beacon_due_out, screen_off_req_out);
		} else {
			park_st.state = FARM_PARK_ST_PROMPT;
			park_st.prompt_rem_ms = FARM_PARK_PROMPT_MS;
		}
	}
}

const farm_parked_t *farm_parked_state(void)
{
	if (!fcov_inited) farm_cov_init();
	park_st.mode = fstore.parked_mode;
	park_st.tx_pwr = fstore.parked_tx_pwr <= 2 ? fstore.parked_tx_pwr : 1;
	return &park_st;
}

// ============================================================================
// 34. Rally Recall (1.8-homestead19: WXV)
// ============================================================================
static farm_rally_t rally_st;
static uint32_t rally_next_tx_ms;
static uint32_t rally_start_dist_m;

static void rally_fill_label(uint8_t wp_idx, char out[12])
{
	static const char *const wp_names[FARM_WP_N] = { "Home", "Bin", "Gate", "Eqpt", "Fence", "Pin 6" };
	if (wp_idx < FARM_WP_N) {

		strncpy(out, wp_names[wp_idx], 11); out[11] = 0;
	} else {
		strcpy(out, "GPS Pin");
	}
}

void farm_rally_reset(void)
{
	memset(&rally_st, 0, sizeof rally_st);
	rally_next_tx_ms = 0;
	rally_start_dist_m = 0;
}

int farm_rally_start(uint32_t my_id, uint8_t wp_idx, uint8_t countdown_min, int32_t lat_e5, int32_t lon_e5, uint8_t seq)
{
	if (farm_emcon_is_on()) return 0;	// Blocked in EMCON (not Distress-class)
	if (wp_idx < FARM_WP_N) {
		const farm_wp_t *w = farm_wp_get(wp_idx);
		if (!w || !w->valid) return 0;
		lat_e5 = w->lat_e5;
		lon_e5 = w->lon_e5;
	} else {
		if (!lat_e5 && !lon_e5) return 0;
	}
	memset(&rally_st, 0, sizeof rally_st);
	rally_st.active = 1;
	rally_st.is_sender = 1;
	rally_st.wp_idx = wp_idx;
	rally_st.seq = seq ? seq : 1u;
	rally_st.countdown_min = countdown_min;
	rally_st.lat_e5 = lat_e5;
	rally_st.lon_e5 = lon_e5;
	rally_st.sender_id = my_id;
	rally_st.rem_ms = (uint32_t)countdown_min * 60000u;
	rally_st.tx_sent = 1;	// caller sends tx #1 immediately
	rally_next_tx_ms = FARM_RALLY_REP_MS;
	rally_fill_label(wp_idx, rally_st.label);
	int ms = farm_fleet_is_member(my_id);
	if (ms >= 0) rally_st.board[ms] = FARM_RALLY_ARRIVED;
	return 1;
}

int farm_rally_stand_down(uint8_t *seq_out)
{
	if (!rally_st.active) return 0;
	if (seq_out) *seq_out = rally_st.seq;
	rally_st.active = 0;
	rally_st.alert_active = 0;
	return 1;
}

void farm_rally_tick(uint32_t dt_ms, int gps_fix, int32_t my_lat_e5, int32_t my_lon_e5, uint8_t speed_mph,
                     int *tx_cmd_due, int *tx_moving_due, int *tx_arrived_due)
{
	if (tx_cmd_due) *tx_cmd_due = 0;
	if (tx_moving_due) *tx_moving_due = 0;
	if (tx_arrived_due) *tx_arrived_due = 0;
	if (!rally_st.active) return;

	if (rally_st.rem_ms > dt_ms) rally_st.rem_ms -= dt_ms;
	else rally_st.rem_ms = 0;

	if (rally_st.is_sender) {
		if (rally_st.tx_sent < FARM_RALLY_REPEATS && !farm_emcon_is_on()) {
			if (rally_next_tx_ms > dt_ms) rally_next_tx_ms -= dt_ms;
			else {
				rally_st.tx_sent++;
				rally_next_tx_ms = FARM_RALLY_REP_MS;
				if (tx_cmd_due) *tx_cmd_due = 1;
			}
		}
		return;
	}

	// Receiver navigation & automatic Moving / Arrived status
	if (gps_fix) {
		uint32_t d = geo_metres_e5(my_lat_e5, my_lon_e5, rally_st.lat_e5, rally_st.lon_e5);
		int brg = geo_bearing_e5(my_lat_e5, my_lon_e5, rally_st.lat_e5, rally_st.lon_e5);
		rally_st.last_dist_m = d;
		rally_st.last_brg_deg = (int16_t)brg;
		if (!rally_start_dist_m) rally_start_dist_m = d ? d : 1u;

		if (!farm_emcon_is_on()) {
			if (!rally_st.arrived_sent && d <= FARM_RALLY_ARRIVE_M) {
				rally_st.arrived_sent = 1;
				rally_st.moving_sent = 1;
				if (tx_arrived_due) *tx_arrived_due = 1;
			} else if (!rally_st.moving_sent &&
			           ((rally_start_dist_m > d + 50u) || speed_mph >= 3u)) {
				rally_st.moving_sent = 1;
				if (tx_moving_due) *tx_moving_due = 1;
			}
		}
	}
}

int farm_rally_on_cmd(uint32_t src_id, uint8_t seq, uint8_t wp_idx, uint8_t countdown_min,
                      int32_t lat_e5, int32_t lon_e5, int *want_ack_out)
{
	if (want_ack_out) *want_ack_out = 0;
	if (!farm_fleet_is_trusted(src_id)) return 0;
	if (rally_st.active && !rally_st.is_sender && rally_st.sender_id == src_id && rally_st.seq == seq) {
		return 0;	// duplicate repeat
	}
	memset(&rally_st, 0, sizeof rally_st);
	rally_st.active = 1;
	rally_st.is_sender = 0;
	rally_st.wp_idx = wp_idx;
	rally_st.seq = seq;
	rally_st.countdown_min = countdown_min;
	rally_st.lat_e5 = lat_e5;
	rally_st.lon_e5 = lon_e5;
	rally_st.sender_id = src_id;
	rally_st.rem_ms = (uint32_t)countdown_min * 60000u;
	rally_st.alert_active = 1;
	rally_start_dist_m = 0;
	rally_fill_label(wp_idx, rally_st.label);
	if (want_ack_out && !farm_emcon_is_on()) *want_ack_out = 1;
	return 1;
}

void farm_rally_on_status(uint32_t src_id, uint8_t seq, uint8_t status_code)
{
	if (!rally_st.active || !rally_st.is_sender) return;
	if (seq && rally_st.seq != seq) return;
	int slot = farm_fleet_is_member(src_id);
	if (slot < 0 || !farm_fleet_is_trusted(src_id)) return;
	if (status_code > rally_st.board[slot] && status_code <= FARM_RALLY_ARRIVED) {
		rally_st.board[slot] = status_code;
	}
}

void farm_rally_on_stand_down(uint32_t src_id, uint8_t seq)
{
	if (!farm_fleet_is_trusted(src_id)) return;
	if (rally_st.active && (!seq || rally_st.seq == seq)) {
		rally_st.active = 0;
		rally_st.alert_active = 0;
	}
}

void farm_rally_dismiss_alert(void) { rally_st.alert_active = 0; }
const farm_rally_t *farm_rally_state(void) { return &rally_st; }

// ============================================================================
// 35. Lost-Radio Stun / Wipe / Untrust + Local Panic Zeroize (1.8-homestead19: WXZ)
// ============================================================================
static uint8_t sec_wipe_reboot_pending;
static uint8_t sec_last_status, sec_last_action;
static uint32_t sec_last_target;

void farm_sec_reset(void)
{
	sec_wipe_reboot_pending = 0;
	sec_last_status = 0;
	sec_last_action = 0;
	sec_last_target = 0;
}

int farm_fleet_is_trusted(uint32_t id)
{
	if (!fcov_inited) farm_cov_init();
	int slot = farm_fleet_is_member(id);
	if (slot < 0) return 0;
	if (fstore.untrust_mask & (uint8_t)(1u << slot)) return 0;
	return 1;
}

uint8_t farm_sec_untrust_mask(void)
{
	if (!fcov_inited) farm_cov_init();
	return (uint8_t)(fstore.untrust_mask & 0x1Fu);
}

int farm_sec_is_stunned(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.stun_active != 0;
}

void farm_sec_set_pin(const char pin4[4])
{
	if (!fcov_inited) farm_cov_init();
	if (!pin4) return;
	crypt_pin_hash8(pin4, fstore.stun_pin_hash);
	fstore.stun_pin_set = 1;
	fstore_save_now();
}

int farm_sec_unlock_pin(const char pin4[4])
{
	if (!fcov_inited) farm_cov_init();
	if (!pin4) return 0;
	uint8_t h[8], expect[8];
	crypt_pin_hash8(pin4, h);
	if (fstore.stun_pin_set) {
		memcpy(expect, fstore.stun_pin_hash, 8);
	} else {
		crypt_pin_hash8("1234", expect);
	}
	uint8_t diff = 0;
	for (int i = 0; i < 8; i++) diff |= (uint8_t)(h[i] ^ expect[i]);
	if (diff != 0) return 0;
	fstore.stun_active = 0;
	fstore_save_now();
	return 1;
}

// Homestead: the commander radio (the only one allowed to send Stun / Wipe / Untrust / Retrust) is chosen by
// the owner instead of being a built-in ID.
// FCV6 pad6 bit 6: this radio is the commander (may send). pad5: fleet slot + 1 of the commander in this
// radio's Private Call contacts (0 = none chosen, all remote commands refused).
int farm_sec_is_commander(void)
{
	if (!fcov_inited) farm_cov_init();
	return (fstore.pad6 & 0x40u) != 0;
}

void farm_sec_set_commander(int on)
{
	if (!fcov_inited) farm_cov_init();
	fstore.pad6 = (uint8_t)(on ? (fstore.pad6 | 0x40u) : (fstore.pad6 & ~0x40u));
	fstore_save_now();
}

int farm_sec_get_commander_slot(void)
{
	if (!fcov_inited) farm_cov_init();
	return (fstore.pad5 >= 1 && fstore.pad5 <= FARM_FLEET_N) ? (int)fstore.pad5 - 1 : -1;
}

uint32_t farm_sec_get_commander_id(void)
{
	int slot = farm_sec_get_commander_slot();
	return slot < 0 ? 0u : farm_fleet_slot_id(slot);
}

void farm_sec_set_commander_slot(int slot)
{
	if (!fcov_inited) farm_cov_init();
	fstore.pad5 = (uint16_t)((slot >= 0 && slot < FARM_FLEET_N) ? slot + 1 : 0);
	fstore_save_now();
}

int farm_sec_prepare_tx(uint32_t my_id, uint32_t dst_id, uint8_t action, uint32_t *ctr_out, uint8_t mac4_out[4])
{
	if (!fcov_inited) farm_cov_init();
	if (!farm_sec_is_commander()) return 0;	// only the radio marked as commander
	if (action < FARM_SEC_ACT_STUN || action > FARM_SEC_ACT_RETRUST) return 0;
	if (!dst_id || farm_fleet_is_member(dst_id) < 0 || dst_id == my_id) return 0;
	uint32_t ctr = fstore.sec_tx_ctr + 1u;
	if (!ctr) ctr = 1u;
	if (!crypt_sec_mac4(my_id, dst_id, action, ctr, mac4_out)) return 0;
	fstore.sec_tx_ctr = ctr;
	// Radio 1 also updates its own local untrust_mask immediately on Untrust/Retrust
	int tslot = farm_fleet_is_member(dst_id);
	if (tslot >= 0) {
		if (action == FARM_SEC_ACT_UNTRUST) fstore.untrust_mask |= (uint8_t)(1u << tslot);
		else if (action == FARM_SEC_ACT_RETRUST) fstore.untrust_mask &= (uint8_t)~(1u << tslot);
	}
	fstore_save_now();
	if (ctr_out) *ctr_out = ctr;
	sec_last_status = 1;
	sec_last_action = action;
	sec_last_target = dst_id;
	return 1;
}

int farm_sec_on_cmd(uint32_t src_id, uint32_t my_id, uint32_t target_id, uint8_t action,
                    uint32_t ctr, const uint8_t mac4[4], int *want_ack_out, int *do_wipe_out)
{
	if (want_ack_out) *want_ack_out = 0;
	if (do_wipe_out) *do_wipe_out = 0;
	if (!fcov_inited) farm_cov_init();
	// Strict Radio 1 sender check
	if (!farm_sec_get_commander_id() || src_id != farm_sec_get_commander_id()) { sec_last_status = 3; return 0; }
	if (action < FARM_SEC_ACT_STUN || action > FARM_SEC_ACT_RETRUST) return 0;
	// Strict monotonic anti-replay counter check
	if (ctr == 0 || ctr <= fstore.sec_rx_ctr) { sec_last_status = 3; return 0; }
	// Strict AES-keyed 4-byte MAC check
	uint8_t expect[4];
	if (!mac4 || !crypt_sec_mac4(src_id, target_id, action, ctr, expect)) { sec_last_status = 3; return 0; }
	uint8_t diff = 0;
	for (int i = 0; i < 4; i++) diff |= (uint8_t)(mac4[i] ^ expect[i]);
	if (diff != 0) { sec_last_status = 3; return 0; }

	// Valid authenticated command: advance & persist anti-replay counter immediately
	fstore.sec_rx_ctr = ctr;

	if (action == FARM_SEC_ACT_UNTRUST || action == FARM_SEC_ACT_RETRUST) {
		int tslot = farm_fleet_is_member(target_id);
		if (tslot >= 0 && target_id != src_id) {
			if (action == FARM_SEC_ACT_UNTRUST) fstore.untrust_mask |= (uint8_t)(1u << tslot);
			else fstore.untrust_mask &= (uint8_t)~(1u << tslot);
		}
		fstore_save_now();
		if (want_ack_out && !farm_emcon_is_on()) *want_ack_out = 1;
		return 1;
	}

	// Stun & Wipe apply only to the named target_id
	if (target_id != my_id) {
		fstore_save_now();
		return 0;
	}

	if (action == FARM_SEC_ACT_STUN) {
		fstore.stun_active = 1;
		fstore_save_now();
		if (want_ack_out && !farm_emcon_is_on()) *want_ack_out = 1;
		return 1;
	}
	if (action == FARM_SEC_ACT_WIPE) {
		fstore_save_now();
		if (want_ack_out && !farm_emcon_is_on()) *want_ack_out = 1;
		if (do_wipe_out) *do_wipe_out = 1;
		return 1;
	}
	return 0;
}

void farm_sec_on_ack(uint32_t src_id, uint8_t action, uint32_t ctr)
{
	(void)ctr;
	if (!farm_fleet_is_member(src_id)) { /* R1 can't be target, slots 1..4 are R2..R5 */ }
	if (sec_last_target == src_id && sec_last_action == action) {
		sec_last_status = 2;
	}
}

void farm_sec_wipe_execute(uint8_t *saved_x_base)
{
	if (!fcov_inited) farm_cov_init();
	// Zeroize all sensitive regions in FCV6: keyring, staged key, waypoints, geofence, coverage, duress PIN
	memset(fstore.key_slots, 0, sizeof fstore.key_slots);
	memset(&fstore.rekey_staged, 0, sizeof fstore.rekey_staged);
	memset(fstore.wp, 0, sizeof fstore.wp);
	memset(&fstore.gf, 0, sizeof fstore.gf);
	memset(fstore.b, 0, sizeof fstore.b);
	fstore.duress_pin_set = 0;
	memset(fstore.duress_pin, 0, sizeof fstore.duress_pin);
	fstore.key_active_slot = 0;
	fstore.key_prev_slot = 0xFF;
	fstore.key_rot_period_days = 0;
	fstore.key_rot_next_day = 0;
	fstore.key_switch_utc_s = 0;
	fstore_save_now();

	// Zeroize RAM breadcrumbs, activity logs, neighbor table, rally state
	farm_bc_clear();
	farm_act_clear();
	farm_nbr_reset();
	farm_rally_reset();

	// Zeroize AES key ID & 32-byte key in saved.x[67..99] (33 bytes) — leaves codeplug channels & firmware intact
	if (saved_x_base) {
		volatile uint8_t *p = (volatile uint8_t *)(saved_x_base + 67);
		for (int i = 0; i < 33; i++) p[i] = 0;
	}
	// Zeroize AES keys in RAM
	crypt_zeroize_ram();
	sec_wipe_reboot_pending = 1;
}

int farm_sec_take_wipe_reboot(void)
{
	if (!sec_wipe_reboot_pending) return 0;
	sec_wipe_reboot_pending = 0;
	return 1;
}

void farm_sec_info(farm_sec_info_t *out)
{
	if (!out) return;
	if (!fcov_inited) farm_cov_init();
	out->stun_active = fstore.stun_active;
	out->untrust_mask = (uint8_t)(fstore.untrust_mask & 0x1Fu);
	out->pin_set = fstore.stun_pin_set;
	out->wipe_reboot_pending = sec_wipe_reboot_pending;
	out->last_status = sec_last_status;
	out->last_action = sec_last_action;
	out->last_target_id = sec_last_target;
	out->rx_ctr = fstore.sec_rx_ctr;
	out->tx_ctr = fstore.sec_tx_ctr;
}

// ============================================================================
// 36. Base VHF<->UHF Farm Bridge (1.8-homestead19)
// ============================================================================
typedef struct {
	uint32_t orig_src;
	uint32_t msg_id;
} bridge_dedup_t;

typedef struct {
	uint8_t active;
	uint8_t target_ch_idx;
	farm_mesh_tx_t tx;
} bridge_q_t;

static bridge_dedup_t br_dedup[FARM_BRIDGE_DEDUP_N];
static uint8_t br_dedup_wr, br_dedup_cnt;
static bridge_q_t br_q[2];
static uint8_t br_cur_side;
static uint32_t br_dwell_ms, br_hang_ms;
static uint32_t br_bridged_cnt, br_dedup_drops;

void farm_bridge_reset(void)
{
	memset(br_dedup, 0, sizeof br_dedup);
	br_dedup_wr = 0; br_dedup_cnt = 0;
	memset(br_q, 0, sizeof br_q);
	br_cur_side = 0; br_dwell_ms = 0; br_hang_ms = 0;
	br_bridged_cnt = 0; br_dedup_drops = 0;
}

void farm_bridge_set(int on, uint8_t vhf_idx, uint8_t uhf_idx)
{
	if (!fcov_inited) farm_cov_init();
	if (vhf_idx > 1) vhf_idx = 0;
	if (uhf_idx < 2 || uhf_idx > 3) uhf_idx = 2;
	fstore.base_bridge_on = (uint8_t)(on != 0);
	fstore.base_vhf_idx = vhf_idx;
	fstore.base_uhf_idx = uhf_idx;
	fstore_save_now();
	if (!on) memset(br_q, 0, sizeof br_q);
}

int farm_bridge_is_on(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.base_bridge_on != 0;
}

uint8_t farm_bridge_vhf_idx(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.base_vhf_idx <= 1 ? fstore.base_vhf_idx : 0u;
}

uint8_t farm_bridge_uhf_idx(void)
{
	if (!fcov_inited) farm_cov_init();
	return (fstore.base_uhf_idx >= 2 && fstore.base_uhf_idx <= 3) ? fstore.base_uhf_idx : 2u;
}

int farm_bridge_tick(uint32_t dt_ms, int busy, uint8_t *want_ch_idx_out)
{
	if (!farm_parked_is_base() || !farm_bridge_is_on()) return 0;
	if (busy) {
		br_hang_ms = FARM_BRIDGE_HANG_MS;
		br_dwell_ms = 0;
		return 0;
	}
	if (br_hang_ms) {
		if (br_hang_ms > dt_ms) { br_hang_ms -= dt_ms; return 0; }
		br_hang_ms = 0;
	}
	br_dwell_ms += dt_ms;
	if (br_dwell_ms >= FARM_BRIDGE_DWELL_MS) {
		br_dwell_ms = 0;
		br_cur_side ^= 1u;
		if (want_ch_idx_out) *want_ch_idx_out = br_cur_side ? farm_bridge_uhf_idx() : farm_bridge_vhf_idx();
		return 1;
	}
	return 0;
}

static int br_seen_or_add(uint32_t orig_src, uint32_t msg_id)
{
	for (uint8_t i = 0; i < br_dedup_cnt; i++) {
		if (br_dedup[i].orig_src == orig_src && br_dedup[i].msg_id == msg_id) {
			br_dedup_drops++;
			return 1;
		}
	}
	br_dedup[br_dedup_wr].orig_src = orig_src;
	br_dedup[br_dedup_wr].msg_id = msg_id;
	br_dedup_wr = (uint8_t)((br_dedup_wr + 1u) % FARM_BRIDGE_DEDUP_N);
	if (br_dedup_cnt < FARM_BRIDGE_DEDUP_N) br_dedup_cnt++;
	return 0;
}

int farm_bridge_enqueue_data(uint32_t orig_src, uint32_t orig_dst, int is_group, uint32_t msg_id,
                             int is_distress, int is_duress, const uint8_t *inner, uint8_t inner_len,
                             uint8_t rx_ch_idx)
{
	if (!farm_parked_is_base() || !farm_bridge_is_on()) return 0;
	if (!orig_src || !inner || !inner_len || inner_len > FARM_MESH_MAX_INNER) return 0;
	if (!farm_fleet_is_trusted(orig_src)) return 0;
	// EMCON: relay only Distress / Duress-class
	if (farm_emcon_is_on() && !is_distress && !is_duress) return 0;
	uint8_t vidx = farm_bridge_vhf_idx(), uidx = farm_bridge_uhf_idx();
	uint8_t tgt_ch;
	if (rx_ch_idx == vidx) tgt_ch = uidx;
	else if (rx_ch_idx == uidx) tgt_ch = vidx;
	else return 0;
	// Dedupe prevents VHF<->UHF ping-pong
	if (br_seen_or_add(orig_src, msg_id)) return 0;
	int slot = -1;
	for (int i = 0; i < 2; i++) if (!br_q[i].active) { slot = i; break; }
	if (slot < 0) return 0;
	br_q[slot].active = 1;
	br_q[slot].target_ch_idx = tgt_ch;
	memset(&br_q[slot].tx, 0, sizeof br_q[slot].tx);
	br_q[slot].tx.orig_src = orig_src;
	br_q[slot].tx.orig_dst = orig_dst;
	br_q[slot].tx.msg_id = msg_id;
	br_q[slot].tx.is_group = (uint8_t)(is_group != 0);
	br_q[slot].tx.hops_left = 1u;
	br_q[slot].tx.is_distress = (uint8_t)(is_distress != 0);
	br_q[slot].tx.is_duress = (uint8_t)(is_duress != 0);
	br_q[slot].tx.inner_len = inner_len;
	memcpy(br_q[slot].tx.inner, inner, inner_len);
	return 1;
}

int farm_bridge_pop_data(uint8_t *target_ch_idx_out, farm_mesh_tx_t *tx_out)
{
	if (!farm_parked_is_base() || !farm_bridge_is_on()) return 0;
	for (int i = 0; i < 2; i++) {
		if (!br_q[i].active) continue;
		if (farm_emcon_is_on() && !br_q[i].tx.is_distress && !br_q[i].tx.is_duress) {
			br_q[i].active = 0;
			continue;
		}
		if (target_ch_idx_out) *target_ch_idx_out = br_q[i].target_ch_idx;
		if (tx_out) *tx_out = br_q[i].tx;
		br_q[i].active = 0;
		br_bridged_cnt++;
		br_hang_ms = FARM_BRIDGE_HANG_MS;
		return 1;
	}
	return 0;
}

int farm_bridge_vrelay_target_ch(uint8_t rx_ch_idx)
{
	if (!farm_parked_is_base() || !farm_bridge_is_on()) return -1;
	uint8_t vidx = farm_bridge_vhf_idx(), uidx = farm_bridge_uhf_idx();
	if (rx_ch_idx == vidx) return (int)uidx;
	if (rx_ch_idx == uidx) return (int)vidx;
	return -1;
}

void farm_bridge_info(farm_bridge_info_t *out)
{
	if (!out) return;
	out->on = (uint8_t)farm_bridge_is_on();
	out->vhf_idx = farm_bridge_vhf_idx();
	out->uhf_idx = farm_bridge_uhf_idx();
	out->cur_side = br_cur_side;
	out->queued = (uint8_t)((br_q[0].active ? 1 : 0) + (br_q[1].active ? 1 : 0));
	out->bridged_cnt = br_bridged_cnt;
	out->dedup_drops = br_dedup_drops;
}

// ============================================================================
// 37. Base NOAA 1050 Hz Weather Alert Watch (1.8-homestead19: WXE)
// ============================================================================
const uint32_t farm_noaa_hz[FARM_NOAA_N] = {
	162400000u, 162425000u, 162450000u, 162475000u, 162500000u, 162525000u, 162550000u
};

static uint8_t wx_dwelling, wx_tx_rem, wx_tx_seq, wx_miss_streak;
static uint32_t wx_wait_ms, wx_dwell_ms, wx_tx_next_ms;
static uint32_t wx_last_alert_ms;
static uint8_t wx_has_alerted;
static uint16_t wx_tone_ms;
static uint32_t wx_alerts_sent;
static uint8_t wx_rx_active, wx_rx_ch, wx_rx_last_seq;
static uint32_t wx_rx_from;

void farm_wx_reset(void)
{
	wx_dwelling = 0; wx_tx_rem = 0; wx_tx_seq = 0; wx_miss_streak = 0;
	wx_wait_ms = 0; wx_dwell_ms = 0; wx_tx_next_ms = 0;
	wx_last_alert_ms = 0; wx_has_alerted = 0;
	wx_tone_ms = 0; wx_alerts_sent = 0;
	wx_rx_active = 0; wx_rx_ch = 6; wx_rx_last_seq = 0; wx_rx_from = 0;
}

void farm_wx_set(int on, uint8_t ch_idx, uint8_t iv_min)
{
	if (!fcov_inited) farm_cov_init();
	if (ch_idx >= FARM_NOAA_N) ch_idx = 6;
	if (iv_min < 1) iv_min = 1;
	if (iv_min > 30) iv_min = 30;
	fstore.base_wx_on = (uint8_t)(on != 0);
	fstore.base_wx_ch = ch_idx;
	fstore.base_wx_min = iv_min;
	fstore_save_now();
	if (!on) { wx_dwelling = 0; wx_tone_ms = 0; }
}

int farm_wx_is_on(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.base_wx_on != 0;
}

uint8_t farm_wx_ch_idx(void)
{
	if (!fcov_inited) farm_cov_init();
	return fstore.base_wx_ch < FARM_NOAA_N ? fstore.base_wx_ch : 6u;
}

uint8_t farm_wx_iv_min(void)
{
	if (!fcov_inited) farm_cov_init();
	return (fstore.base_wx_min >= 1 && fstore.base_wx_min <= 30) ? fstore.base_wx_min : 5u;
}

// Pure integer Q14 Goertzel 1050 Hz detector (for 8 kHz PCM: 2*cos(2*pi*1050/8000) = 1.356341 -> Q14 = 22222)
int farm_wx_goertzel_detect(const int16_t *pcm, int n, int sample_rate)
{
	if (!pcm || n < 40 || sample_rate <= 0) return 0;
	// Compute Q14 coeff for 1050 Hz (exact precomputed for 8000 Hz, cosf fallback otherwise)
	int32_t coeff_q14 = 22222;
	if (sample_rate != 8000) {
		float w = 6.2831853f * 1050.0f / (float)sample_rate;
		float w2 = w * w;
		float cw = 1.0f - w2 * (0.5f - w2 * (1.0f / 24.0f - w2 / 720.0f));
		coeff_q14 = (int32_t)(2.0f * cw * 16384.0f);
	}
	int64_t s1 = 0, s2 = 0, energy = 0;
	for (int i = 0; i < n; i++) {
		int32_t x = (int32_t)pcm[i] >> 3;	// scale down to avoid any overflow
		energy += (int64_t)x * (int64_t)x;
		int64_t s0 = (int64_t)x + ((coeff_q14 * s1) >> 14) - s2;
		s2 = s1;
		s1 = s0;
	}
	// Minimum signal energy threshold (ignores silence / squelch noise floor)
	if (energy < (int64_t)n * 64) return 0;
	// Goertzel power at 1050 Hz: P = s1^2 + s2^2 - coeff*s1*s2; normalized to total energy: (2 * P) / (N * energy)
	int64_t p1050 = s1 * s1 + s2 * s2 - ((coeff_q14 * s1) >> 14) * s2;
	if (p1050 <= 0) return 0;
	// Pure sine at 1050 Hz gives 2*P / (N*energy) ~= 1.0; require >= 0.45 (i.e. 200*P >= 45*N*energy)
	return (p1050 * 200 >= energy * (int64_t)n * 45) ? 1 : 0;
}

int farm_wx_feed_pcm(const int16_t *pcm, int n, int sample_rate, uint32_t now_ms)
{
	if (!pcm || n <= 0 || sample_rate <= 0) return 0;
	uint16_t blk_ms = (uint16_t)((uint32_t)n * 1000u / (uint32_t)sample_rate);
	if (!blk_ms) blk_ms = 1;
	int hit = farm_wx_goertzel_detect(pcm, n, sample_rate);
	if (hit) {
		wx_miss_streak = 0;
		if (wx_tone_ms < 10000u) wx_tone_ms = (uint16_t)(wx_tone_ms + blk_ms);
	} else {
		if (++wx_miss_streak >= 2) wx_tone_ms = 0;
		return 0;
	}
	if (wx_tone_ms >= FARM_WX_CONFIRM_MS) {
		wx_tone_ms = 0;
		wx_dwelling = 0;
		// Rate limit to once per 15 min
		if (wx_has_alerted && (now_ms - wx_last_alert_ms) < FARM_WX_RATELIM_MS) return 0;
		wx_has_alerted = 1;
		wx_last_alert_ms = now_ms;
		wx_alerts_sent++;
		if (!farm_emcon_is_on()) {
			wx_tx_seq++;
			if (!wx_tx_seq) wx_tx_seq = 1;
			wx_tx_rem = FARM_WX_REPEATS;
			wx_tx_next_ms = 0;
		}
		return 1;
	}
	return 0;
}

void farm_wx_tick(uint32_t dt_ms, int farm_busy, uint32_t now_ms,
                  int *dwell_active_out, uint32_t *noaa_hz_out, int *tx_alert_due_out, uint8_t *seq_out)
{
	(void)now_ms;
	if (dwell_active_out) *dwell_active_out = 0;
	if (noaa_hz_out) *noaa_hz_out = farm_noaa_hz[farm_wx_ch_idx()];
	if (tx_alert_due_out) *tx_alert_due_out = 0;
	if (seq_out) *seq_out = wx_tx_seq;

	// Pending 3x encrypted WX ALERT broadcast (blocked in EMCON)
	if (wx_tx_rem) {
		if (farm_emcon_is_on()) { wx_tx_rem = 0; }
		else if (wx_tx_next_ms > dt_ms) { wx_tx_next_ms -= dt_ms; }
		else if (!farm_busy) {
			wx_tx_rem--;
			wx_tx_next_ms = FARM_WX_REP_MS;
			if (tx_alert_due_out) *tx_alert_due_out = 1;
			if (seq_out) *seq_out = wx_tx_seq;
		}
	}

	if (!farm_parked_is_base() || !farm_wx_is_on()) {
		wx_dwelling = 0;
		return;
	}

	if (wx_dwelling) {
		wx_dwell_ms += dt_ms;
		uint32_t limit = (wx_tone_ms >= 400u) ? FARM_WX_EXT_MS : FARM_WX_DWELL_MS;
		if (wx_dwell_ms >= limit) {
			wx_dwelling = 0;
			wx_dwell_ms = 0;
			wx_wait_ms = 0;
		} else {
			if (dwell_active_out) *dwell_active_out = 1;
		}
		return;
	}

	uint32_t iv_ms = (uint32_t)farm_wx_iv_min() * 60000u;
	if (wx_wait_ms < iv_ms) wx_wait_ms += dt_ms;
	if (wx_wait_ms >= iv_ms && !farm_busy && !wx_tx_rem) {
		wx_dwelling = 1;
		wx_dwell_ms = 0;
		wx_tone_ms = 0;
		wx_miss_streak = 0;
		if (dwell_active_out) *dwell_active_out = 1;
	}
}

int farm_wx_on_alert(uint32_t src_id, uint8_t seq, uint8_t noaa_idx)
{
	if (!farm_fleet_is_trusted(src_id)) return 0;
	if (seq && wx_rx_last_seq == seq && wx_rx_from == src_id) return 0;
	wx_rx_last_seq = seq;
	wx_rx_from = src_id;
	wx_rx_ch = noaa_idx < FARM_NOAA_N ? noaa_idx : 6u;
	wx_rx_active = 1;
	return 1;
}

int farm_wx_take_rx_alert(uint32_t *from_id_out, uint8_t *noaa_idx_out)
{
	if (!wx_rx_active) return 0;
	wx_rx_active = 0;
	if (from_id_out) *from_id_out = wx_rx_from;
	if (noaa_idx_out) *noaa_idx_out = wx_rx_ch;
	return 1;
}

void farm_wx_info(farm_wx_info_t *out)
{
	if (!out) return;
	out->on = (uint8_t)farm_wx_is_on();
	out->ch_idx = farm_wx_ch_idx();
	out->iv_min = farm_wx_iv_min();
	out->dwelling = wx_dwelling;
	out->tone_ms = wx_tone_ms;
	out->alerts_sent = wx_alerts_sent;
	out->rx_alert_active = wx_rx_active;
	out->rx_noaa_idx = wx_rx_ch;
	out->rx_from_id = wx_rx_from;
}
