// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32 (1.8-homestead14): Farm Suite core state & logic
// homestead14: 16. Last-Call DMR Voice Replay, 17. Battery Cold-Sag Auto-Stepdown,
//          18. Strict Fleet Allowlist + IV Replay Guard, 19. Silent RFI Watch + Cross-Band Hop,
//          20. One-Tap Live Homing Screen
// homestead12: 1. Auto-Power, 2. Check-In Watch, 3. Coverage Map, 4. Find-Radio Beacon, 5. Status Pings
// homestead13: 6. Silent Link Check, 7. GPS Geofence, 8. Breadcrumbs (4x5), 9. Encrypted Distress,
//          10. Saved Waypoints (6 slots + OTA share), 11. Daylight (Sunrise/Sunset/Last Light),
//          12. Speed & Heading telemetry, 13. Solo Auto-Echo, 14. Auto-Sunset Night Mode, 15. Activity Log
#pragma once
#include <stdint.h>

// ---- 1. Link-Margin Auto-Power ----
#define FARM_APWR_STALE_MS 300000u	// 5 minutes staleness timeout -> fallback to channel default
void farm_autopwr_set_on(int on);
int farm_autopwr_is_on(void);
void farm_autopwr_note_rssi(int vfo, int zone, int idx, int rssi_dbm, uint32_t now_ms);
void farm_autopwr_manual_lock(int vfo, int zone, int idx);
void farm_autopwr_clear_locks(void);
int farm_autopwr_get(int vfo, int zone, int idx, uint32_t now_ms, int *pwr_out);

// ---- 2. Silent Check-In Watch ----
enum {
	FARM_WATCH_ARMED = 0,
	FARM_WATCH_PING1 = 1,
	FARM_WATCH_PING2 = 2,
	FARM_WATCH_MISSED = 3,
};
#define FARM_WATCH_RETRY_MS 15000u	// 15 s retry window per ping
void farm_watch_set(uint32_t target_id, uint32_t interval_ms);	// interval_ms == 0 disables
void farm_watch_get(uint32_t *target_id, uint32_t *interval_ms, uint32_t *rem_ms, int *state);
void farm_watch_heard(uint32_t src_id);
void farm_watch_tick(uint32_t dt_ms);
int farm_watch_take_ping(uint32_t *dst_out);
int farm_watch_alert_take(uint32_t *target_out);
int farm_watch_alert_active(uint32_t *target_out);
void farm_watch_alert_dismiss(void);

// ---- 3. Passive Farm Coverage & Best-Band Advisor + Persistent v2 Flash Store ----
enum { FARM_BAND_VHF = 0, FARM_BAND_UHF = 1 };
typedef struct {
	uint16_t count;
	int32_t rssi_sum;
	uint16_t max_mi10;		// max distance in tenths of a mile
} farm_cov_bucket_t;

// homestead12 v1 flash struct (kept for backward-compatible migration on boot)
typedef struct {
	uint32_t magic;
	uint32_t seq;
	farm_cov_bucket_t b[8][2];	// [0=N..7=NW][0=VHF <250 MHz, 1=UHF >=250 MHz]
	uint32_t crc;
} farm_cov_store_t;

// Geofence persistent config
enum { FARM_GF_MODE_SAVED = 0, FARM_GF_MODE_FOLLOW = 1 };	// 2..7 = Saved Waypoint 0..5
enum { FARM_GF_TRIG_ARRIVE = 0, FARM_GF_TRIG_LEAVE = 1, FARM_GF_TRIG_BOTH = 2 };
typedef struct {
	uint8_t enabled;
	uint8_t mode;			// 0=Saved Here, 1=Follow Me, 2..7=WP 0..5
	uint8_t radius_idx;		// 0=0.25mi, 1=0.5mi, 2=1.0mi, 3=2.0mi, 4=5.0mi
	uint8_t trigger;		// 0=Arrive, 1=Leave, 2=Both
	int32_t lat_e5;
	int32_t lon_e5;
	uint8_t has_wp;
	uint8_t pad[3];
} farm_gf_cfg_t;

// Saved Farm Waypoint slot (6 preset slots)
#define FARM_WP_N 6
typedef struct {
	int32_t lat_e5;
	int32_t lon_e5;
	uint8_t valid;
	uint8_t pad[3];
} farm_wp_t;

// homestead13 v2 flash store in FLASH_FARM_COV (0x748000) — zero bytes touched in saved_t!
typedef struct {
	uint32_t magic;			// "FCV2" = 0x46435632u
	uint32_t seq;
	farm_cov_bucket_t b[8][2];
	farm_gf_cfg_t gf;
	farm_wp_t wp[FARM_WP_N];
	uint32_t link_anchor_id;
	uint8_t night_mode;		// 0=Off, 1=On, 2=Auto (Sunset)
	uint8_t pad[3];
	uint32_t crc;
} farm_store_v2_t;

// homestead14 v3 flash store in FLASH_FARM_COV (0x748000) — zero bytes touched in saved_t!
typedef struct {
	uint32_t magic;			// "FCV3" = 0x46435633u
	uint32_t seq;
	farm_cov_bucket_t b[8][2];
	farm_gf_cfg_t gf;
	farm_wp_t wp[FARM_WP_N];
	uint32_t link_anchor_id;
	uint8_t night_mode;		// 0=Off, 1=On, 2=Auto (Sunset)
	uint8_t batt_stepdown_on;	// 1=On (default), 0=Off
	uint8_t fleet_guard_on;		// 1=On (default), 0=Off
	uint8_t rfi_watch_on;		// 1=On (default), 0=Off
	uint8_t homing_iv_sec;		// 30 (default) or 60
	uint8_t pad[3];
	uint32_t crc;
} farm_store_v3_t;

// homestead17 v4 flash store in FLASH_FARM_COV (0x748000) — zero bytes touched in saved_t!
typedef struct {
	uint32_t magic;			// "FCV4" = 0x46435634u
	uint32_t seq;
	farm_cov_bucket_t b[8][2];
	farm_gf_cfg_t gf;
	farm_wp_t wp[FARM_WP_N];
	uint32_t link_anchor_id;
	uint8_t night_mode;		// 0=Off, 1=On, 2=Auto (Sunset)
	uint8_t batt_stepdown_on;	// 1=On (default), 0=Off
	uint8_t fleet_guard_on;		// 1=On (default), 0=Off
	uint8_t rfi_watch_on;		// 1=On (default), 0=Off
	uint8_t homing_iv_sec;		// 30 (default) or 60
	int8_t  rfi_thresh_dbm;		// default -100 dBm
	uint8_t speed_limit_mph;	// 0=Off, 10, 15, 20, 25, 35, 45
	uint8_t rot_period_min;		// 0=Off, 5, 10, 15, 30
	uint32_t speed_parent_id;	// default 0 (first Private Call contact)
	uint8_t duress_pin_set;		// 0=Off, 1=configured
	char    duress_pin[4];		// 4 ASCII digits
	uint8_t pad4[3];
	uint32_t crc;
} farm_store_v4_t;

// homestead18 v5 flash store in FLASH_FARM_COV (0x748000) — zero bytes touched in saved_t!
#define FARM_KEY_SLOTS 4
typedef struct {
	uint8_t used;
	uint8_t key_id;
	uint8_t pad[2];
	uint8_t key[32];
} farm_key_slot_t;

typedef struct {
	uint8_t valid;
	uint8_t session_id;
	uint8_t new_slot;
	uint8_t new_kid;
	uint8_t kcv[3];
	uint8_t pad;
	uint8_t key[32];
} farm_rekey_staged_t;

typedef struct {
	uint32_t magic;			// "FCV5" = 0x46435635u
	uint32_t seq;
	farm_cov_bucket_t b[8][2];
	farm_gf_cfg_t gf;
	farm_wp_t wp[FARM_WP_N];
	uint32_t link_anchor_id;
	uint8_t night_mode;		// 0=Off, 1=On, 2=Auto (Sunset)
	uint8_t batt_stepdown_on;	// 1=On (default), 0=Off
	uint8_t fleet_guard_on;		// 1=On (default), 0=Off
	uint8_t rfi_watch_on;		// 1=On (default), 0=Off
	uint8_t homing_iv_sec;		// 30 (default) or 60
	int8_t  rfi_thresh_dbm;		// default -100 dBm
	uint8_t speed_limit_mph;	// 0=Off, 10, 15, 20, 25, 35, 45
	uint8_t rot_period_min;		// 0=Off, 5, 10, 15, 30
	uint32_t speed_parent_id;	// default 0 (first Private Call contact)
	uint8_t duress_pin_set;		// 0=Off, 1=configured
	char    duress_pin[4];		// 4 ASCII digits
	// homestead18 additions (all default Off)
	uint8_t mesh_on;		// 0=Off (default), 1=On
	uint8_t mesh_hop_limit;		// 1..4 (default 3)
	uint8_t voice_relay_on;		// 0=Off (default), 1=On
	uint8_t dark_sched_on;		// 0=Off (default), 1=On
	uint8_t dark_start_hh;		// 0..23 (default 21)
	uint8_t dark_end_hh;		// 0..23 (default 5)
	uint8_t key_active_slot;	// 0..3 (default 0)
	uint8_t key_prev_slot;		// 0..3, 0xFF=none
	uint16_t key_rot_period_days;	// 0=Off (default), 7, 14, 30, 90
	uint16_t pad5;
	uint32_t key_rot_next_day;	// UTC days since 1970-01-01 (0=unscheduled)
	uint32_t key_switch_utc_s;	// UTC epoch seconds of last key switch (24h grace RX)
	farm_key_slot_t key_slots[FARM_KEY_SLOTS];
	farm_rekey_staged_t rekey_staged;
	uint32_t crc;
} farm_store_v5_t;

// homestead19 v6 flash store in FLASH_FARM_COV (0x748000) — migrates seamlessly from FCV5, zero padding
typedef struct {
	uint32_t magic;			// "FCV6" = 0x46435636u
	uint32_t seq;
	farm_cov_bucket_t b[8][2];
	farm_gf_cfg_t gf;
	farm_wp_t wp[FARM_WP_N];
	uint32_t link_anchor_id;
	uint8_t night_mode;		// 0=Off, 1=On, 2=Auto (Sunset)
	uint8_t batt_stepdown_on;	// 1=On (default), 0=Off
	uint8_t fleet_guard_on;		// 1=On (default), 0=Off
	uint8_t rfi_watch_on;		// 1=On (default), 0=Off
	uint8_t homing_iv_sec;		// 30 (default) or 60
	int8_t  rfi_thresh_dbm;		// default -100 dBm
	uint8_t speed_limit_mph;	// 0=Off, 10, 15, 20, 25, 35, 45
	uint8_t rot_period_min;		// 0=Off, 5, 10, 15, 30
	uint32_t speed_parent_id;	// default 0 (first Private Call contact)
	uint8_t duress_pin_set;		// 0=Off, 1=configured
	char    duress_pin[4];		// 4 ASCII digits
	// homestead18 additions
	uint8_t mesh_on;		// 0=Off (default), 1=On
	uint8_t mesh_hop_limit;		// 1..4 (default 3)
	uint8_t voice_relay_on;		// 0=Off (default), 1=On
	uint8_t dark_sched_on;		// 0=Off (default), 1=On
	uint8_t dark_start_hh;		// 0..23 (default 21)
	uint8_t dark_end_hh;		// 0..23 (default 5)
	uint8_t key_active_slot;	// 0..3 (default 0)
	uint8_t key_prev_slot;		// 0..3, 0xFF=none
	uint16_t key_rot_period_days;	// 0=Off (default), 7, 14, 30, 90
	uint16_t pad5;
	uint32_t key_rot_next_day;	// UTC days since 1970-01-01 (0=unscheduled)
	uint32_t key_switch_utc_s;	// UTC epoch seconds of last key switch (24h grace RX)
	farm_key_slot_t key_slots[FARM_KEY_SLOTS];
	farm_rekey_staged_t rekey_staged;
	// homestead19 additions (all 4-byte aligned, zero trailing padding)
	uint8_t parked_mode;		// 0=Off, 1=Ask (default), 2=Auto, 3=Base (permanent indoor relay)
	uint8_t stun_active;		// 0=normal, 1=stunned (persists across reboot)
	uint8_t stun_pin_set;		// 0=default ("1234"), 1=custom hashed PIN
	uint8_t untrust_mask;		// bits 0..4 = Radio 1..5 untrusted by Fleet Guard
	uint8_t stun_pin_hash[8];	// one-way 8-byte AES hash of 4-digit Stun PIN
	uint32_t sec_rx_ctr;		// monotonic anti-replay counter for received WXZ
	uint32_t sec_tx_ctr;		// monotonic TX counter for Radio 1 WXZ commands
	uint8_t parked_tx_pwr;		// 0=Low, 1=Mid (default), 2=High (for Base/Parked relayed TX)
	uint8_t base_bridge_on;		// 0=Off (default), 1=VHF<->UHF farm bridge in Base mode
	uint8_t base_vhf_idx;		// 0=VHF1 (default), 1=VHF2
	uint8_t base_uhf_idx;		// 2=UHF1 (default), 3=UHF2
	uint8_t base_wx_on;		// 0=Off (default), 1=NOAA 1050 Hz WAT watch in Base mode
	uint8_t base_wx_ch;		// 0..6 = 162.400..162.550 MHz (default 6 = 162.550)
	uint8_t base_wx_min;		// check interval in minutes (default 5)
	uint8_t pad6;			// 1.8-homestead19e: bit 2 wake screen on missed call, bit 3 log FM activity (both default Off). 1.8-homestead19d: bit 0 fixed position On (default 0 = Off); bit 1 stuck-PTT detector OFF (default 0 = On)
	uint32_t crc;
} farm_store_v6_t;

extern const char *const farm_dir8[8];
extern const char *const farm_dir16[16];
void farm_cov_init(void);
void farm_cov_reset_cache(void);	// for host tests reloading flash
void farm_cov_record(uint32_t freq_hz, int rssi_dbm, int32_t my_lat_e5, int32_t my_lon_e5, int32_t src_lat_e5, int32_t src_lon_e5);
void farm_cov_record_bearing(uint32_t freq_hz, int rssi_dbm, int bearing_deg, uint32_t metres);
const farm_cov_bucket_t *farm_cov_bucket(int sector, int band);
int farm_cov_best_band(int sector, int *diff_db);	// -1 none, 0 VHF, 1 UHF, 2 tie
int farm_cov_save_if_dirty(int force);
void farm_cov_clear(void);
uint32_t farm_cov_total_samples(void);

// ---- 4. GPS-Free Find-Radio Beacon ----
#define FARM_BCN_DURATION_MS 60000u	// hard 60 s auto-stop on target
#define FARM_BCN_PERIOD_MS   4000u	// 4 s pulse/chirp cadence
void farm_bcn_set_enabled(int on);
int farm_bcn_is_enabled(void);
int farm_bcn_target_start(uint32_t requester_id, uint32_t now_ms);
void farm_bcn_target_stop(void);
int farm_bcn_target_active(uint32_t *rem_ms_out);
void farm_bcn_target_tick(uint32_t dt_ms, int *chirp_due, int *rf_due, uint32_t *requester_out);

// Requester side (Foxhunt / RSSI proximity)
void farm_find_start(uint32_t target_id, uint32_t now_ms);
void farm_find_stop(void);
int farm_find_active(void);
uint32_t farm_find_target(void);
void farm_find_note_rssi(uint32_t src_id, int rssi_dbm, uint32_t now_ms);
int farm_find_state(int *rssi_out, int *peak_out, uint32_t *pulses_out, uint32_t *age_ms_out, uint32_t now_ms);
int farm_find_beep_hz(int rssi_dbm);	// rising pitch 450..2000 Hz
int farm_find_take_pulse_beep(int *hz_out);

// ---- 5. 1-Key Silent Status Pings ----
enum {
	FARM_STAT_COPY = 1,
	FARM_STAT_OMW  = 2,
	FARM_STAT_CALL = 3,
};
const char *farm_status_label(uint8_t code);

// ---- 6. Silent 1-Tap Link Check (WXL) ----
enum {
	FARM_LINK_IDLE = 0,
	FARM_LINK_WAIT = 1,
	FARM_LINK_OK   = 2,
	FARM_LINK_NONE = 3,
};
#define FARM_LINK_TIMEOUT_MS 4000u
typedef struct {
	uint8_t state;
	uint8_t seq;
	uint8_t has_gps;
	uint8_t spd_mph;
	uint8_t hdg16;
	int8_t local_rssi;
	int8_t remote_rssi;
	uint8_t batt_pct;		// 0..100, 0xFF = unknown (homestead14)
	uint8_t batt_weak;		// 1 = remote pack weak/sagging (homestead14)
	uint8_t max_spd_mph;		// remote session max speed mph (0xFF = unknown, homestead17)
	uint32_t target_id;
	uint32_t elapsed_ms;
} farm_link_t;
void farm_link_anchor_set(uint32_t id);
uint32_t farm_link_anchor_get(void);
void farm_link_start(uint32_t target_id, uint8_t seq);
int farm_link_on_ack(uint32_t src_id, uint8_t seq, int local_rssi, int remote_rssi, int has_gps, uint8_t spd_mph, uint8_t hdg16);
void farm_link_note_batt(uint8_t batt_pct, uint8_t batt_weak);
void farm_link_note_max_spd(uint8_t max_spd_mph);
int farm_link_tick(uint32_t dt_ms);	// returns 1 when state transitions to FARM_LINK_NONE
const farm_link_t *farm_link_state(void);

// ---- 7. GPS Geofence / Arrival Alert ----
#define FARM_GF_RADII_N 5
extern const uint16_t farm_gf_radii_m[FARM_GF_RADII_N];
extern const char *const farm_gf_radii_lbl[FARM_GF_RADII_N];
typedef struct {
	uint32_t id;
	uint8_t arrived;		// 1=arrived, 0=left
	uint16_t mi10;
} farm_gf_ev_t;
const farm_gf_cfg_t *farm_gf_cfg(void);
void farm_gf_set(const farm_gf_cfg_t *cfg);
int farm_gf_set_here(int32_t lat_e5, int32_t lon_e5);
int farm_gf_center(int has_my_gps, int32_t my_lat, int32_t my_lon, int32_t *clat, int32_t *clon);
int farm_gf_update(uint32_t src_id, int32_t src_lat, int32_t src_lon, int has_my_gps, int32_t my_lat, int32_t my_lon);
int farm_gf_take_event(farm_gf_ev_t *out);
int farm_gf_last_event(farm_gf_ev_t *out);
void farm_gf_reset_states(void);
int farm_gf_tracked_count(void);

// ---- 8. Last-5 Breadcrumb Trail per Radio (4 radios x 5 points) ----
#define FARM_BC_RADIOS 4
#define FARM_BC_PTS    5
typedef struct {
	int32_t lat_e5;
	int32_t lon_e5;
	uint32_t t_ms;
	int8_t rssi;
	uint8_t valid;
} farm_bc_pt_t;
void farm_bc_record(uint32_t id, int32_t lat_e5, int32_t lon_e5, int rssi_dbm, uint32_t now_ms);
int farm_bc_count_ids(void);
uint32_t farm_bc_id_at(int idx);
int farm_bc_get(uint32_t id, farm_bc_pt_t out[FARM_BC_PTS]);	// newest-first, returns count 0..5
int farm_bc_move_dir(uint32_t id, int *dir8_out);		// 1 if >=2 pts & moved >=15m, else 0
void farm_bc_clear(void);

// ---- 9. Encrypted Distress Burst (WXD) ----
#define FARM_DISTRESS_PERIOD_MS 30000u
void farm_distress_tx_start(uint32_t now_ms);
void farm_distress_tx_stop(void);
int farm_distress_tx_active(void);
void farm_distress_tx_acked(uint32_t by_id);
int farm_distress_tx_tick(uint32_t dt_ms);			// returns 1 when a WXD burst is due
void farm_distress_tx_state(int *active, uint32_t *rem_ms, uint32_t *tx_count, uint32_t *acked_by);
void farm_distress_rx_trigger(uint32_t from_id, int has_gps, int encrypted, uint32_t now_ms);
int farm_distress_rx_active(uint32_t *from_id, int *has_gps, int *encrypted);
void farm_distress_rx_dismiss(void);
// homestead17 G: Covert Duress (shares WXD with flags|=4; zero sender UI/alarm; no receiver ACK)
void farm_duress_tx_start(uint32_t now_ms);
void farm_duress_tx_stop(void);
int farm_duress_tx_active(void);
int farm_duress_tx_tick(uint32_t dt_ms);
void farm_distress_rx_trigger_ex(uint32_t from_id, int has_gps, int encrypted, int is_duress, uint32_t now_ms);
int farm_distress_rx_is_duress(void);
int farm_duress_pin_is_set(void);
int farm_duress_pin_check(const char attempt[4]);
void farm_duress_pin_set(const char pin4[4]);
void farm_duress_pin_clear(void);

// ---- 10. Saved Farm Waypoints ("Guide Me Back" + OTA Share WXP) ----
extern const char *const farm_wp_names[FARM_WP_N];
const farm_wp_t *farm_wp_get(int slot);
int farm_wp_set(int slot, int32_t lat_e5, int32_t lon_e5);
int farm_wp_clear(int slot);
int farm_wp_count(void);

// ---- 11. Offline GPS Sunrise / Sunset & Last-Light Countdown ----
typedef struct {
	uint8_t valid;
	uint8_t is_night;		// 1 between sunset and sunrise
	uint8_t rise_h, rise_m;		// local HH:MM
	uint8_t set_h, set_m;		// local HH:MM
	uint8_t dusk_h, dusk_m;		// civil twilight (-6 deg) local HH:MM
	int16_t min_to_set;		// >0 minutes until sunset, <=0 past sunset
	int16_t min_to_dusk;		// >0 minutes until last light, <=0 past last light
	int16_t min_to_rise;		// >0 minutes until next sunrise
} farm_daylight_t;
int farm_daylight_calc(int year_full, int month, int day, int utc_h, int utc_m, int tz_off_min,
                       int32_t lat_e5, int32_t lon_e5, farm_daylight_t *out);

// ---- 12. Speed & Heading Telemetry ----
typedef struct {
	uint32_t id;
	uint8_t spd_mph;
	uint8_t hdg16;			// 0..15 (16-point compass), 0xFF = unknown
	uint8_t valid;
} farm_motion_t;
uint8_t farm_gps_mph(uint16_t speed_kmh10);
uint8_t farm_gps_hdg16(uint16_t course10, int have_course);
void farm_motion_note(uint32_t id, uint8_t spd_mph, uint8_t hdg16);
int farm_motion_get(uint32_t id, uint8_t *spd_mph, uint8_t *hdg16);
char *farm_motion_fmt(char *p, uint8_t spd_mph, uint8_t hdg16);	// "34mph S" or "Stopped"

// ---- 13. Solo Antenna & Coverage Auto-Echo Mode ----
#define FARM_ECHO_DELAY_MS 500u
void farm_echo_set(int on);
int farm_echo_is_on(void);
void farm_echo_note_rx(uint32_t src_id, int rssi_dbm);
void farm_echo_on_call_end(void);
int farm_echo_tick(uint32_t dt_ms, uint32_t *dst_out, int8_t *rssi_out);

// ---- 14. Auto-Sunset Night Mode ----
enum { FARM_NIGHT_OFF = 0, FARM_NIGHT_ON = 1, FARM_NIGHT_AUTO = 2 };
void farm_night_set_mode(int mode);
int farm_night_get_mode(void);
int farm_night_update_solar(int is_night_now);	// returns 1 if active state changed
int farm_night_is_active(void);

// ---- 15. Missed Activity Log (8-entry RAM ring buffer) ----
#define FARM_ACT_N 8
enum {
	FARM_ACT_VOICE = 1,
	FARM_ACT_COPY  = 2,
	FARM_ACT_OMW   = 3,
	FARM_ACT_CALL  = 4,
	FARM_ACT_PIN   = 5,
	FARM_ACT_ECHO  = 6,
	FARM_ACT_LINK  = 7,
	FARM_ACT_DISTRESS = 8,
	FARM_ACT_UNAUTH   = 9,
	FARM_ACT_REPLAY   = 10,
	FARM_ACT_RFI      = 11,
	FARM_ACT_MOVE     = 12,
	FARM_ACT_SPEED    = 13,
	FARM_ACT_RANGE    = 14,
	FARM_ACT_DURESS   = 15,
};
typedef struct {
	uint32_t id;
	uint32_t t_ms;
	int8_t rssi;
	uint8_t kind;
	uint16_t mi10;			// 0xFFFF = no GPS distance
	uint8_t dir8;			// 0..7
	uint8_t valid;
} farm_act_t;
void farm_act_add(uint32_t id, uint8_t kind, int rssi_dbm, uint32_t now_ms, int has_dist, uint16_t mi10, uint8_t dir8);
int farm_act_count(void);
const farm_act_t *farm_act_get(int idx);	// 0 = newest
const char *farm_act_kind_label(uint8_t kind);
void farm_act_clear(void);

// ---- 16. Last-Call DMR Voice Replay (~8 s AMBE+2 Ring Buffer) ----
#define FARM_REPLAY_MAX_FRAMES 400u	// 400 x 20 ms = 8.0 s (3,600 B RAM)
#define FARM_REPLAY_MIN_FRAMES 10u	// 10 x 20 ms = 200 ms kerchunk reject
typedef struct {
	uint32_t caller_id;
	uint32_t call_ms;
	uint16_t count;			// 0..400 buffered frames
	uint16_t play_idx;		// current playback position
	uint8_t playing;
} farm_replay_info_t;
void farm_replay_clear(void);
void farm_replay_rx_start(uint32_t src_id, uint32_t now_ms);
void farm_replay_rx_frame(const uint8_t frame9[9]);
int farm_replay_start(void);
int farm_replay_next(uint8_t frame_out[9]);
void farm_replay_abort(void);
int farm_replay_playing(void);
void farm_replay_info(farm_replay_info_t *out);

// ---- 17. Battery Load-Sag Diagnostics & Cold-Weather Auto-Stepdown ----
enum { FARM_BATT_OK = 0, FARM_BATT_COLD = 1, FARM_BATT_WEAK = 2 };
#define FARM_BATT_SAG_FLOOR_MV   6800u	// 2S Li-ion loaded floor for H->M->L stepdown
#define FARM_BATT_COLD_DELTA_MV   450u	// moderate sag threshold
#define FARM_BATT_WEAK_DELTA_MV   900u	// severe sag threshold
#define FARM_BATT_STEP_COOL_MS    800u	// hysteresis cooldown between steps
typedef struct {
	uint16_t v_idle_mv;
	uint16_t v_load_mv;
	uint16_t delta_mv;
	uint16_t worst_delta_mv;
	uint8_t status;			// FARM_BATT_OK / COLD / WEAK
	uint8_t stepdowns;
	uint8_t auto_stepdown;
	uint8_t valid;
} farm_batt_t;
void farm_batt_reset(void);
void farm_batt_set_stepdown(int on);
int farm_batt_stepdown_is_on(void);
void farm_batt_tx_start(uint16_t v_idle_mv);
int farm_batt_tx_sample(uint16_t v_load_mv, uint32_t tx_elapsed_ms, int cur_pwr, int *new_pwr_out);
const farm_batt_t *farm_batt_state(void);
const char *farm_batt_status_label(uint8_t status);
uint8_t farm_batt_pack_byte(uint8_t pct, int weak);
void farm_batt_unpack_byte(uint8_t b, uint8_t *pct_out, uint8_t *weak_out);

// ---- 18. Strict Fleet Allowlist for LRRP/Data + Spoof/Replay Alert ----
#define FARM_FLEET_N 5
#define FARM_IV_HIST_N 8
int farm_fleet_private_count(void);
uint32_t farm_fleet_slot_id(int slot);
typedef struct {
	uint8_t enabled;
	uint16_t unauth_cnt;
	uint16_t replay_cnt;
	uint32_t last_src;
	uint8_t last_kind;		// 0=none, 1=UNAUTH, 2=REPLAY
	uint8_t alert_new;
} farm_guard_t;
int farm_fleet_is_member(uint32_t id);	// returns 0..4 or -1
void farm_guard_set_on(int on);
int farm_guard_is_on(void);
void farm_guard_reset_state(void);
int farm_guard_check_iv(uint32_t src_id, uint32_t iv);	// 1=fresh, 0=REPLAY
int farm_guard_allow_data(uint32_t src_id, int aes_authenticated, uint32_t nonce, int on_enc_farm_ch, int rssi_dbm, uint32_t now_ms);
void farm_guard_note_voice(uint32_t src_id, int crypt_state, uint32_t mi, int on_enc_farm_ch, int rssi_dbm, uint32_t now_ms);
const farm_guard_t *farm_guard_state(void);
int farm_guard_take_alert(uint32_t *src_out, uint8_t *kind_out);

// ---- 19. Silent RF Jamming / RFI Watch + 1-Tap Cross-Band Hop ----
#define FARM_RFI_THRESH_DEFAULT_DBM (-100)
#define FARM_RFI_REARM_CLEAR_MS     30000u
#define FARM_RFI_HOLD_MS    8000u
typedef struct {
	uint8_t enabled;
	uint8_t alert_active;
	uint8_t alert_new;
	int16_t cur_dbm;
	int16_t peak_dbm;
	uint32_t high_ms;
	uint32_t clear_ms;		// 30 s clear timer after Back dismiss
	uint8_t dismissed;		// 1 while waiting for 30 s clear to re-arm
	int8_t thresh_dbm;		// configurable threshold (default -100 dBm)
} farm_rfi_t;
void farm_rfi_set_on(int on);
int farm_rfi_is_on(void);
void farm_rfi_reset(void);
void farm_rfi_tick(int rssi_dbm, int valid_sync, int on_enc_farm_ch, uint32_t dt_ms, uint32_t now_ms);
const farm_rfi_t *farm_rfi_state(void);
int farm_rfi_take_alert(int16_t *dbm_out);
void farm_rfi_dismiss(void);
void farm_rfi_set_thresh(int8_t dbm);
int8_t farm_rfi_get_thresh(void);
int farm_rfi_next_hop_idx(const uint32_t *ch_rx_hz, int n, int cur_idx);	// VHF1->UHF1->VHF2->UHF2

// ---- 20. One-Tap "Come-To-Me" Live Homing Screen ----
#define FARM_HOMING_ARRIVE_M  50u
#define FARM_HOMING_REARM_M   75u
typedef struct {
	uint8_t active;
	uint8_t arrived;
	uint8_t chime_due;
	uint8_t ping_due;
	uint8_t iv_sec;			// 30 or 60
	uint8_t has_fix;
	uint8_t tgt_spd;
	uint8_t tgt_hdg16;
	uint32_t target_id;
	uint32_t last_fix_ms;
	uint32_t ping_elapsed_ms;
	int32_t tgt_lat_e5;
	int32_t tgt_lon_e5;
	uint32_t dist_m;
	uint16_t mi10;
	int16_t bearing_deg;
} farm_homing_t;
#define FARM_UV32_TARGET_ID 0xFFFFFF00u
#define FARM_IS_UV32_ID(id) (((id) & 0xFFFFFF00u) == FARM_UV32_TARGET_ID)
void farm_homing_start(uint32_t target_id, uint32_t now_ms);
void farm_homing_stop(void);
int farm_homing_active(void);
void farm_homing_set_iv(uint8_t sec);
uint8_t farm_homing_get_iv(void);
void farm_homing_tick(uint32_t dt_ms);
int farm_homing_take_ping(uint32_t *dst_out);
void farm_homing_force_ping(void);
int farm_homing_update_pos(uint32_t src_id, int32_t my_lat_e5, int32_t my_lon_e5,
                           int32_t tgt_lat_e5, int32_t tgt_lon_e5, uint8_t spd, uint8_t hdg16, uint32_t now_ms);
int farm_homing_take_arrival_chime(void);
const farm_homing_t *farm_homing_state(void);

// ---- 21. Farm Channel Table & Fleet Channel Move (WXQ) ----
#define FARM_CH_N 4
extern const uint32_t farm_ch_hz[FARM_CH_N];		// VHF1, VHF2, UHF1, UHF2
extern const char *const farm_ch_name[FARM_CH_N];
int farm_freq_to_idx(uint32_t rx_hz);			// 0..3 or -1 (matches within +-1 kHz)
int farm_next_hop_ch_idx(int cur_ch_idx);		// VH1(0)->UH1(2)->VH2(1)->UH2(3)->VH1(0)

#define FARM_MOVE_REPEATS     3u
#define FARM_MOVE_REP_MS      1200u			// 3 sends over ~2.4..3 s
#define FARM_MOVE_SWITCH_MS   5000u			// sender waits 5 s then switches itself
#define FARM_MOVE_RX_DELAY_MS 1200u			// receiver waits 1.2 s so silent ACK goes out first
typedef struct {
	uint8_t active;			// 1 while sender is running a Fleet Move
	uint8_t done;			// 1 after sender switched (keeps ACK list visible)
	uint8_t target_idx;		// 0..3
	uint8_t seq;
	uint8_t tx_sent;		// 0..3
	uint8_t ack_mask;		// bit 0..4 = Radio 1..5 ACKed
	uint32_t elapsed_ms;
	uint32_t next_tx_ms;
	uint8_t rx_pending;		// 1 when receiver is about to switch
	uint8_t rx_target_idx;
	uint32_t rx_from_id;
	uint32_t rx_delay_ms;
} farm_move_t;
void farm_move_start(uint8_t target_idx, uint8_t seq);
void farm_move_cancel(void);
void farm_move_on_ack(uint32_t src_id, uint8_t seq, uint8_t target_idx);
int farm_move_on_cmd(uint32_t src_id, uint8_t seq, uint8_t target_idx, int emcon);	// 1 if fresh cmd accepted
void farm_move_tick(uint32_t dt_ms, int *tx_due, uint8_t *tx_target, uint8_t *tx_seq, int *switch_due, uint8_t *sw_target);
const farm_move_t *farm_move_state(void);

// ---- 22. Speed Watch and Log ----
#define FARM_SPEED_HOLD_MS   10000u			// >= 10 s over limit triggers alert
#define FARM_SPEED_REARM_MS  30000u			// >= 30 s below (limit - 3) re-arms
#define FARM_SPEED_HYST_MPH  3u
typedef struct {
	uint8_t limit_mph;		// 0=Off, 10, 15, 20, 25, 35, 45
	uint32_t parent_id;		// default 0 (first Private Call contact)
	uint8_t armed;			// 1 = ready to alert
	uint8_t cur_mph;
	uint32_t over_ms;
	uint32_t below_ms;
	uint8_t max_mph;		// session max speed
	uint8_t max_valid;
	uint8_t max_h, max_m;		// UTC HH:MM of session max
	int32_t max_lat_e5, max_lon_e5;
	uint8_t beep_due;
	uint8_t alert_due;
	uint8_t alert_mph;
} farm_speed_t;
void farm_speed_set_limit(uint8_t mph);
uint8_t farm_speed_get_limit(void);
void farm_speed_set_parent(uint32_t id);
uint32_t farm_speed_get_parent(void);
void farm_speed_reset_session(void);
void farm_speed_tick(int has_gps, uint8_t spd_mph, int32_t lat_e5, int32_t lon_e5, uint8_t utc_h, uint8_t utc_m, uint32_t dt_ms);
int farm_speed_take_beep(void);
int farm_speed_take_alert(uint32_t *parent_out, uint8_t *mph_out);
const farm_speed_t *farm_speed_state(void);

// ---- 23. Range HOT / COLD + Firing Fan (WXR) ----
#define FARM_RANGE_RECAST_MS  60000u			// rebroadcast HOT every 60 s
#define FARM_RANGE_TIMEOUT_MS (4u * 3600000u)		// 4 h auto-clear without rebroadcast
#define FARM_RANGE_FAN_CHK_MS 5000u			// check firing fan every 5 s
#define FARM_RANGE_FAN_ALERT_COOL_MS 15000u		// rate-limit in-fan TX alert to shooter
extern const uint16_t farm_range_dist_m[4];		// 0.25, 0.5, 1.0, 2.0 mi in metres
extern const char *const farm_range_dist_lbl[4];
extern const uint8_t farm_range_half_deg[3];		// 15, 30, 45
typedef struct {
	uint8_t hot;			// 1 = RANGE HOT active
	uint8_t is_shooter;		// 1 = this radio initiated HOT
	uint8_t acked_local;		// receiver pressed OK to ACK
	uint8_t seq;
	uint8_t ack_mask;		// shooter: bit 0..4 = Radio 1..5 ACKed
	uint32_t shooter_id;
	uint16_t fan_bearing;		// 0..359 deg
	uint8_t fan_dist_idx;		// 0..3
	uint8_t fan_half_deg;		// 15, 30, 45
	uint8_t has_gps;
	int32_t shooter_lat_e5;
	int32_t shooter_lon_e5;
	uint32_t since_rx_ms;		// time since last HOT / rebroadcast (auto-clear at 4 h)
	uint32_t recast_ms;		// shooter rebroadcast timer (60 s)
	uint8_t cold_rep_left;		// extra COLD repeat
	uint32_t cold_rep_ms;
	// Receiver firing-fan check
	uint32_t fan_chk_ms;
	uint32_t fan_tx_cool_ms;
	uint8_t in_fan;			// 1 = receiver is inside firing fan
	uint16_t in_fan_dist_m;
	uint8_t in_fan_tx_due;
	uint8_t new_hot_beep;
	// Shooter received in-fan alarm from another radio
	uint8_t intruder_active;
	uint32_t intruder_id;
	uint16_t intruder_dist_m;
} farm_range_t;
int farm_range_in_fan(int32_t shooter_lat, int32_t shooter_lon, uint16_t bearing_deg, uint16_t max_dist_m,
                      uint8_t half_deg, int32_t tgt_lat, int32_t tgt_lon, uint16_t *dist_m_out);
void farm_range_set_fan(uint16_t bearing_deg, uint8_t dist_idx, uint8_t half_deg);
void farm_range_go_hot(uint32_t my_id, uint8_t seq, int has_gps, int32_t lat_e5, int32_t lon_e5);
void farm_range_go_cold(uint8_t seq);
void farm_range_on_rx(uint32_t src_id, uint8_t seq, int is_hot, int has_gps, int32_t lat_e5, int32_t lon_e5,
                      uint16_t bearing_deg, uint8_t dist_idx, uint8_t half_deg);
void farm_range_on_ack(uint32_t src_id);
void farm_range_on_intruder(uint32_t src_id, uint16_t dist_m);
void farm_range_local_ack(void);
void farm_range_dismiss_intruder(void);
void farm_range_tick(uint32_t dt_ms, int has_gps, int32_t my_lat_e5, int32_t my_lon_e5,
                     int *recast_hot_due, int *recast_cold_due, int *in_fan_tx_due);
int farm_range_take_hot_beep(void);
const farm_range_t *farm_range_state(void);

// ---- 24. EMCON (Go Dark, session-only) ----
void farm_emcon_set(int on);
int farm_emcon_is_on(void);

// ---- 25. GPS-Time Synced Channel Rotation ----
typedef struct {
	uint8_t period_min;		// 0=Off, 5, 10, 15, 30
	uint8_t have_time;		// 1 = valid GPS UTC time
	uint8_t on_farm_ch;		// 1 = currently on one of the 4 farm channels
	uint8_t target_idx;		// 0..3
	uint8_t deferred;		// 1 = hop waiting for call/TX to end
	uint16_t rem_s;			// seconds remaining until next hop
	uint64_t last_slot;
	uint8_t slot_init;
} farm_rot_t;
uint64_t farm_utc_epoch_s(int year_full, int month, int day, int hour, int minute, int second);
void farm_rot_set_period(uint8_t period_min);
uint8_t farm_rot_get_period(void);
void farm_rot_disable_external(void);	// called on Fleet Move RX / Jam hop
int farm_rot_tick(int on_farm_ch, int cur_ch_idx, int busy, int has_utc, uint64_t utc_s, uint8_t *hop_idx_out);
const farm_rot_t *farm_rot_state(void);

// ---- 26. 3-Bearing Direction Finding (DF) Fix ----
#define FARM_DF_MAX 3
typedef struct {
	int32_t lat_e5;
	int32_t lon_e5;
	uint16_t bearing_deg;		// true signal bearing 0..359 (after +180 if null mode)
	uint8_t valid;
} farm_df_obs_t;
typedef struct {
	uint8_t valid;
	uint8_t shallow_warn;		// 1 if min pairwise angle < 20 deg
	uint8_t behind_warn;		// 1 if intersection is behind any observer ray
	int32_t lat_e5;
	int32_t lon_e5;
	uint32_t rms_m;			// RMS perpendicular residual in metres
	uint16_t min_angle_deg;		// smallest acute angle between any pair of rays
} farm_df_res_t;
void farm_df_clear(void);
void farm_df_set_null_mode(int on);
int farm_df_null_mode(void);
void farm_df_note_rssi(int rssi_dbm);
void farm_df_reset_peak(void);
int farm_df_cur_rssi(void);
int farm_df_peak_rssi(void);
int farm_df_add(int32_t lat_e5, int32_t lon_e5, uint16_t raw_bearing_deg);	// applies +180 if null_mode
int farm_df_count(void);
const farm_df_obs_t *farm_df_obs(int idx);
int farm_df_solve(const farm_df_obs_t *obs, int n, farm_df_res_t *out);

// ---- 28. Farm Mesh (1.8-homestead18: multi-hop managed flooding for farm data) ----
#define FARM_MESH_DEDUP_N  32
#define FARM_MESH_Q_N       4
#define FARM_MESH_MAX_INNER 60
#define FARM_MESH_ACK_N     8
typedef struct {
	uint32_t orig_src;
	uint32_t orig_dst;
	uint32_t msg_id;
	uint32_t relay_id;		// 1.8-homestead19: 0=managed flood, >0=directed relay ID
	uint8_t is_group;
	uint8_t hops_left;
	uint8_t is_distress;
	uint8_t is_duress;
	uint8_t inner_len;
	uint8_t inner[FARM_MESH_MAX_INNER];
} farm_mesh_tx_t;

typedef struct {
	uint8_t on;
	uint8_t hop_limit;		// 1..4 (default 3)
	uint8_t queued;
	uint32_t relayed_cnt;
	uint32_t cancelled_cnt;		// managed-flooding cancellations
	uint32_t dedup_drops;
	uint32_t last_rcpt_dst;
	uint32_t last_rcpt_id;
	uint8_t last_rcpt_ok;		// 1 = delivery receipt received
} farm_mesh_info_t;

void farm_mesh_reset(void);
void farm_mesh_set_on(int on);
int farm_mesh_is_on(void);
void farm_mesh_set_hops(uint8_t hops);
uint8_t farm_mesh_get_hops(void);
int farm_mesh_seen_or_add(uint32_t orig_src, uint32_t msg_id);	// 1 if dup, 0 if fresh (added)
void farm_mesh_on_heard_relay(uint32_t orig_src, uint32_t msg_id);
int farm_mesh_enqueue(uint32_t orig_src, uint32_t orig_dst, int is_group, uint32_t msg_id,
                      uint8_t hops_left, int is_distress, int is_duress,
                      const uint8_t *inner, uint8_t inner_len, uint32_t rand_seed);
int farm_mesh_tick(uint32_t dt_ms, int channel_busy, farm_mesh_tx_t *out);
void farm_mesh_track_sent(uint32_t dst, uint32_t msg_id);
int farm_mesh_on_receipt(uint32_t from_id, uint32_t msg_id);
void farm_mesh_info(farm_mesh_info_t *out);

// ---- 29. Voice Relay (1.8-homestead18: store-and-forward DMR voice, reuses Voice Replay buffer) ----
enum {
	FARM_VR_IDLE = 0,
	FARM_VR_REC  = 1,
	FARM_VR_HOLD = 2,
	FARM_VR_TX   = 3,
};
#define FARM_VR_HOLDOFF_MS 450u
typedef struct {
	uint32_t dst;
	uint32_t orig_src;
	uint8_t is_group;
	uint16_t frames;
	uint8_t clipped;
} farm_vrelay_job_t;

typedef struct {
	uint8_t on;
	uint8_t state;
	uint8_t clipped;
	uint16_t last_frames;
	uint32_t last_src;
	uint32_t relayed_cnt;
} farm_vrelay_info_t;

void farm_vrelay_reset(void);
void farm_vrelay_set_on(int on);
int farm_vrelay_is_on(void);
void farm_vrelay_on_call_start(uint32_t src_id, uint32_t dst_id, int is_group,
                               int is_encrypted, int is_relayed_marker, int on_farm_ch, uint32_t my_id);
void farm_vrelay_on_call_end(void);
int farm_vrelay_tick(uint32_t dt_ms, int channel_busy, farm_vrelay_job_t *job_out);
int farm_vrelay_tx_next(uint8_t frame_out[9]);
void farm_vrelay_tx_done(void);
void farm_vrelay_info(farm_vrelay_info_t *out);

// ---- 30. Fleet Go Dark (1.8-homestead18: WXG command + optional local-time Dark Window) ----
#define FARM_GD_REPEATS 3u
#define FARM_GD_REP_MS  1200u
typedef struct {
	uint8_t active;
	uint8_t done;
	uint8_t go_light;		// 0=Go Dark, 1=Go Light
	uint8_t silent;			// 1=Silent (no ACKs requested)
	uint8_t seq;
	uint8_t tx_sent;
	uint8_t ack_mask;		// bit 0..4 = Radio 1..5 ACKed
	uint32_t next_tx_ms;
	uint8_t sched_on;
	uint8_t sched_start_hh;
	uint8_t sched_end_hh;
	uint8_t sched_in_win;
	uint8_t pending_emcon;		// receiver: enter EMCON right after tiny ACK TX
} farm_godark_t;

void farm_godark_start(int go_light, int silent, uint8_t seq);
void farm_godark_cancel(void);
void farm_godark_tick(uint32_t dt_ms, int *tx_due, uint8_t *go_light_out, uint8_t *silent_out, uint8_t *seq_out);
int farm_godark_on_cmd(uint32_t src_id, uint8_t seq, int go_light, int silent, int *want_ack_out);
void farm_godark_on_ack(uint32_t src_id, uint8_t seq);
void farm_godark_after_ack_tx(void);
void farm_dark_sched_set(int on, uint8_t start_hh, uint8_t end_hh);
void farm_dark_sched_get(uint8_t *on, uint8_t *start_hh, uint8_t *end_hh);
void farm_dark_sched_tick(int has_time, int local_hour);
const farm_godark_t *farm_godark_state(void);

// ---- 31. Key Rotation & Over-The-Air Rekey (1.8-homestead18: 4-slot keyring + 24h grace + WXK) ----
#define FARM_KEY_GRACE_S 86400u
enum {
	FARM_RK_IDLE       = 0,
	FARM_RK_OFFERING   = 1,
	FARM_RK_COMMITTING = 2,
	FARM_RK_DONE       = 3,
	FARM_RK_ABORTED    = 4,
};
enum {
	FARM_RK_TX_NONE   = 0,
	FARM_RK_TX_OFFER  = 1,
	FARM_RK_TX_COMMIT = 2,
	FARM_RK_TX_ABORT  = 3,
};
typedef struct {
	uint8_t kind;			// FARM_RK_TX_*
	uint32_t dst;			// unicast for OFFER, 0xFFFFFF for COMMIT/ABORT
	uint8_t session_id;
	uint8_t new_slot;
	uint8_t new_kid;
	uint8_t delay_s;
	uint8_t kcv[3];
	uint8_t new_key[32];
} farm_rekey_tx_t;

typedef struct {
	uint8_t state;
	uint8_t session_id;
	uint8_t target_mask;		// bits 0..4 intended radios
	uint8_t ack_mask;		// bits 0..4 ACKed radios
	uint8_t active_slot;		// 0..3
	uint8_t prev_slot;		// 0..3 or 0xFF
	uint8_t slot_used_mask;		// bits 0..3 populated
	uint8_t staged_valid;
	uint8_t staged_slot;
	uint8_t staged_kid;
	uint8_t grace_active;
	uint16_t rot_period_days;	// 0=Off, 7, 14, 30, 90
	uint32_t rot_next_day;		// UTC day
	uint32_t commit_rem_ms;
	char active_fp[13];		// 12-hex-char fingerprint (never raw key)
	char staged_fp[13];
} farm_rekey_info_t;

void farm_key_boot_sync(uint8_t saved_type, uint8_t saved_kid, const uint8_t saved_key[32], uint64_t now_utc_s);
void farm_key_apply_to_saved(uint8_t *saved_kid, uint8_t saved_key[32]);
int farm_key_set_slot(uint8_t slot, uint8_t kid, const uint8_t key32[32]);
void farm_key_rot_set(uint16_t period_days, uint32_t now_utc_day);
uint16_t farm_key_rot_get(void);
int farm_key_rot_tick(int has_utc, uint64_t utc_s, int *switched_out);

int farm_rekey_start(uint8_t target_mask, uint8_t new_slot, uint8_t new_kid, uint32_t entropy_mix, uint32_t my_id);
void farm_rekey_abort(int *send_abort_out, uint8_t *sess_out);
int farm_rekey_tick(uint32_t dt_ms, int has_utc, uint64_t utc_s, farm_rekey_tx_t *tx_out, int *switched_out);
int farm_rekey_on_offer(uint32_t src_id, uint8_t session_id, uint8_t new_slot, uint8_t new_kid,
                        const uint8_t kcv3[3], const uint8_t new_key[32]);
int farm_rekey_on_offer_ack(uint32_t src_id, uint8_t session_id, const uint8_t kcv2[2]);
int farm_rekey_on_commit(uint32_t src_id, uint8_t session_id, uint8_t new_slot, uint8_t new_kid,
                         uint8_t delay_s, const uint8_t kcv3[3]);
int farm_rekey_on_abort(uint32_t src_id, uint8_t session_id);
int farm_rekey_auto_adopt(uint64_t utc_s);	// called when RX matches staged key (missed COMMIT)
void farm_rekey_info(farm_rekey_info_t *out, int has_utc, uint64_t utc_s);

// ---- 32. Smart Relay Pick, Neighbor Table, Reach & Auto-Retry (1.8-homestead19) ----
#define FARM_NBR_STALE_MS    600000u	// 10 minutes staleness timeout
#define FARM_NBR_MIN_BATT    20u	// skip relay candidates under 20% battery
#define FARM_NBR_PARKED_BONUS 8		// +8 dB score preference for active Parked Relay
#define FARM_NBR_BASE_BONUS   14	// +14 dB strong preference for permanent Base Relay
#define FARM_NBR_FLAG_VALID  1u
#define FARM_NBR_FLAG_PARKED 2u
#define FARM_NBR_FLAG_WEAK   4u
#define FARM_NBR_FLAG_BASE   8u

typedef struct {
	uint32_t id;
	int8_t   rssi_dbm;		// direct last RSSI heard (0 = unknown)
	uint8_t  batt_pct;		// 0 = unknown, 1..100
	uint8_t  flags;			// FARM_NBR_FLAG_*
	uint8_t  pad;
	uint32_t last_seen_ms;
	int8_t   peer_rssi[FARM_FLEET_N]; // what this neighbor hears for R1..R5 (0 = unknown)
} farm_nbr_t;

enum {
	FARM_REACH_ME      = 0,
	FARM_REACH_DIRECT  = 1,
	FARM_REACH_VIA     = 2,
	FARM_REACH_UNREACH = 3,
};

typedef struct {
	uint8_t  kind;			// FARM_REACH_*
	int8_t   rssi_dbm;		// direct RSSI or min-of-links via RSSI
	uint8_t  via_slot;		// 0..4 if FARM_REACH_VIA
	uint8_t  batt_pct;
	uint8_t  is_parked;		// 0=normal, 1=Parked Relay, 2=Base Relay
	uint8_t  untrusted;
	uint32_t age_ms;
} farm_reach_t;

enum {
	FARM_REL_IDLE      = 0,
	FARM_REL_WAIT      = 1,
	FARM_REL_DELIVERED = 2,
	FARM_REL_FAILED    = 3,
};
#define FARM_REL_MAX_TRIES 3u

typedef struct {
	uint8_t  state;			// FARM_REL_*
	uint8_t  tries;			// 0..3
	uint8_t  via_slot;		// 0=direct, 1..5=Radio 1..5
	int8_t   via_rssi;		// dBm of relay link (0 if unknown)
	uint32_t dst;
	uint32_t msg_id;
	uint32_t relay_id;		// currently targeted relay (0=flood)
} farm_rel_status_t;

void farm_nbr_reset(void);
void farm_nbr_note_rx(uint32_t src_id, int rssi_dbm, uint8_t batt_pct, int is_parked, uint32_t now_ms);
void farm_nbr_note_report(uint32_t src_id, uint8_t batt_pct, int is_parked, const int8_t peer_rssi[FARM_FLEET_N], uint32_t now_ms);
void farm_nbr_build_report(uint32_t now_ms, int8_t out_rssi[FARM_FLEET_N]);
uint32_t farm_nbr_pick_relay(uint32_t my_id, uint32_t dst_id, uint32_t now_ms, int8_t *link_rssi_out);
void farm_nbr_reach(uint32_t my_id, int fleet_idx, uint32_t now_ms, farm_reach_t *out);
const farm_nbr_t *farm_nbr_entry(int fleet_idx);
// homestead5 Command Center: local-only latest received fleet position, independent
// of the breadcrumb ring. No new packets or persistent settings.
#define FARM_CMD_DIST_UNKNOWN UINT32_MAX
typedef struct { uint32_t metres, age_ms; } farm_cmd_pos_t;
enum { FARM_CMD_NO_ORIGIN, FARM_CMD_GPS_ORIGIN, FARM_CMD_HOME_ORIGIN };
int farm_cmd_origin(int gps_ok, int32_t *lat_e5, int32_t *lon_e5);
int farm_cmd_position(int slot, int origin, int32_t base_lat, int32_t base_lon,
                      uint32_t now_ms, farm_cmd_pos_t *out);

uint32_t farm_nbr_active_parked_relay(uint32_t now_ms);

// Directed WXM enqueue + delivery retry with backoff (10s / 15s / 20s, max 3)
int farm_mesh_enqueue_ex(uint32_t orig_src, uint32_t orig_dst, int is_group, uint32_t msg_id,
                         uint8_t hops_left, uint32_t relay_id, int is_distress, int is_duress,
                         const uint8_t *inner, uint8_t inner_len, uint32_t rand_seed);
int farm_mesh_on_receipt_ex(uint32_t from_id, uint32_t msg_id, uint8_t via_slot, int8_t via_rssi);
void farm_rel_reset(void);
void farm_rel_start(uint32_t dst, uint32_t msg_id, int is_group, const uint8_t *inner, uint8_t inner_len, uint32_t now_ms);
int farm_rel_on_ack(uint32_t from_id, uint32_t msg_id, uint8_t via_slot, int8_t via_rssi);
int farm_rel_tick(uint32_t dt_ms, uint32_t my_id, uint32_t now_ms, farm_mesh_tx_t *tx_out);
void farm_rel_status(farm_rel_status_t *out);

// ---- 33. Parked Relay Mode (1.8-homestead19) ----
// Hardware note: DM-32UV has NO dedicated charger-detect GPIO/ADC pin; external power is
// inferred from idle battery_mv() (held >= 8200 mV, rising >= +50 mV, or flat >= 8050 mV / 2 min).
enum {
	FARM_PARK_OFF  = 0,
	FARM_PARK_ASK  = 1,		// default: prompt "Become relay? OK/Back", auto-accept 10s
	FARM_PARK_AUTO = 2,
	FARM_PARK_BASE = 3,		// permanent indoor Base relay (attic antenna; persists across reboot)
};
enum {
	FARM_PARK_ST_IDLE   = 0,
	FARM_PARK_ST_PROMPT = 1,
	FARM_PARK_ST_ACTIVE = 2,
};
#define FARM_PARK_STAT_MS    120000u	// 2 min stationary (<20 m)
#define FARM_PARK_STAT_M     20u	// 20 m radius
#define FARM_PARK_MOVE_MPH   5u		// >= 5 mph releases Parked Relay
#define FARM_PARK_PROMPT_MS  10000u	// 10 s auto-accept

typedef struct {
	uint8_t  mode;			// FARM_PARK_OFF / ASK / AUTO
	uint8_t  state;			// FARM_PARK_ST_*
	uint8_t  manual_post;		// 1 = started via manual Relay Post toggle
	uint8_t  ext_pwr;		// 1 = external power inferred from idle battery_mv()
	uint8_t  stationary;		// 1 = GPS stationary <20 m for >= 2 min
	uint8_t  screen_off;		// 1 = screen off & keypad locked
	uint8_t  duty_drop_mid;		// 1 = thermal/duty guard dropped relayed TX from High to Mid
	uint8_t  duty_pct;		// 0..100 rolling relay TX duty %
	uint32_t prompt_rem_ms;		// countdown remaining in PROMPT state
	uint32_t stat_ms;		// elapsed stationary ms
	uint16_t last_mv;
	uint8_t  saved_mesh;
	uint8_t  saved_vrelay;
	uint8_t  is_base;		// 1 = active in permanent Base mode
	uint8_t  tx_pwr;		// 0=Low, 1=Mid (default), 2=High
	uint8_t  exit_confirm;		// 1 = Base hold-Back exit awaiting OK confirm
} farm_parked_t;

void farm_parked_reset(void);
void farm_parked_set_mode(uint8_t mode);
uint8_t farm_parked_get_mode(void);
void farm_parked_set_tx_pwr(uint8_t pwr);
uint8_t farm_parked_get_tx_pwr(void);
// 1.8-homestead19d: base fixed-position fallback (pad6 bit 0, default Off) and the stuck-PTT detector (pad6 bit 1 inverted, default On)
int farm_fixed_pos_on(void);
void farm_fixed_pos_set(int on);
// no live fix, option On and the Home waypoint saved: *lat/*lon = Home, returns 1 (the caller flags the packet fixed)
int farm_fixed_pos_apply(int has_fix, int32_t *lat_e5, int32_t *lon_e5);
int farm_stuck_ptt_on(void);
void farm_stuck_ptt_set(int on);
int farm_check_opts(void);
void farm_check_toggle(int bit);
int farm_mc_opts(void);		// 1.8-homestead19e: pad6 bits 2-3
void farm_mc_opts_set(int opts);
int farm_parked_is_base(void);
int farm_parked_role_code(void);	// 0=none, 1=Parked, 2=Base
void farm_parked_base_exit_request(void);
void farm_parked_base_exit_confirm(int confirm, int *beacon_due_out);
void farm_parked_note_batt(uint16_t mv, int is_txing, uint32_t now_ms);
void farm_parked_note_relay_tx(uint32_t tx_dur_ms);
int farm_parked_relay_power(int base_power);	// High (2) when active, Mid (1) if duty high, else base_power
int farm_parked_is_active(void);
int farm_parked_is_prompting(void);
int farm_parked_is_locked(void);
int farm_parked_manual_toggle(int gps_fix, uint8_t speed_mph, int force_override, int *beacon_due_out);
void farm_parked_prompt_answer(int accept, int *beacon_due_out);
void farm_parked_exit(int *beacon_due_out);
void farm_parked_wake_screen(void);
void farm_parked_tick(uint32_t dt_ms, int gps_fix, int32_t lat_e5, int32_t lon_e5, uint8_t speed_mph,
                      int *beacon_due_out, int *screen_off_req_out);
const farm_parked_t *farm_parked_state(void);

// ---- 34. Rally Recall (1.8-homestead19: WXV) ----
// EMCON policy: Blocked in EMCON (not Distress-class; Go Dark stays radio-silent).
#define FARM_RALLY_REPEATS   3u
#define FARM_RALLY_REP_MS    1200u
#define FARM_RALLY_ARRIVE_M  30u
enum {
	FARM_RALLY_NONE    = 0,
	FARM_RALLY_ACK     = 1,
	FARM_RALLY_MOVING  = 2,
	FARM_RALLY_ARRIVED = 3,
};
typedef struct {
	uint8_t  active;
	uint8_t  is_sender;
	uint8_t  wp_idx;		// 0..5 saved waypoint, 6=Current GPS
	uint8_t  seq;
	uint8_t  countdown_min;		// 0=Off, 5, 10, 15
	uint8_t  tx_sent;
	uint8_t  board[FARM_FLEET_N];	// FARM_RALLY_* per R1..R5
	uint8_t  arrived_sent;
	uint8_t  moving_sent;
	uint8_t  alert_active;
	int32_t  lat_e5;
	int32_t  lon_e5;
	uint32_t sender_id;
	uint32_t rem_ms;		// countdown remaining ms (0 if off/expired)
	uint32_t last_dist_m;
	int16_t  last_brg_deg;
	char     label[12];
} farm_rally_t;

void farm_rally_reset(void);
int farm_rally_start(uint32_t my_id, uint8_t wp_idx, uint8_t countdown_min, int32_t lat_e5, int32_t lon_e5, uint8_t seq);
int farm_rally_stand_down(uint8_t *seq_out);
void farm_rally_tick(uint32_t dt_ms, int gps_fix, int32_t my_lat_e5, int32_t my_lon_e5, uint8_t speed_mph,
                     int *tx_cmd_due, int *tx_moving_due, int *tx_arrived_due);
int farm_rally_on_cmd(uint32_t src_id, uint8_t seq, uint8_t wp_idx, uint8_t countdown_min,
                      int32_t lat_e5, int32_t lon_e5, int *want_ack_out);
void farm_rally_on_status(uint32_t src_id, uint8_t seq, uint8_t status_code);	// 1=ACK, 2=Moving, 3=Arrived
void farm_rally_on_stand_down(uint32_t src_id, uint8_t seq);
void farm_rally_dismiss_alert(void);
const farm_rally_t *farm_rally_state(void);

// ---- 35. Lost-Radio Stun / Wipe / Untrust + Local Panic Zeroize (1.8-homestead19: WXZ) ----
// Homestead: the commander is chosen by the owner (see farm_sec_is_commander / farm_sec_get_commander_id)
int farm_sec_is_commander(void);
void farm_sec_set_commander(int on);
int farm_sec_get_commander_slot(void);
uint32_t farm_sec_get_commander_id(void);
void farm_sec_set_commander_slot(int slot);
enum {
	FARM_SEC_ACT_STUN    = 1,
	FARM_SEC_ACT_WIPE    = 2,
	FARM_SEC_ACT_UNTRUST = 3,
	FARM_SEC_ACT_RETRUST = 4,
	FARM_SEC_ACT_ACK     = 5,
};
typedef struct {
	uint8_t  stun_active;
	uint8_t  untrust_mask;		// bits 0..4 = R1..R5 untrusted
	uint8_t  pin_set;		// 0=default "1234", 1=custom hashed
	uint8_t  wipe_reboot_pending;	// 1 = wipe executed, reboot radio after ACK/flush
	uint8_t  last_status;		// 0=idle, 1=sent, 2=acked, 3=rejected
	uint8_t  last_action;
	uint32_t last_target_id;
	uint32_t rx_ctr;
	uint32_t tx_ctr;
} farm_sec_info_t;

void farm_sec_reset(void);
int farm_fleet_is_trusted(uint32_t id);	// 1 if fleet member AND not untrusted
uint8_t farm_sec_untrust_mask(void);
int farm_sec_is_stunned(void);
void farm_sec_set_pin(const char pin4[4]);
int farm_sec_unlock_pin(const char pin4[4]);	// 1 if PIN matched (clears stun & saves), 0 wrong
int farm_sec_prepare_tx(uint32_t my_id, uint32_t dst_id, uint8_t action, uint32_t *ctr_out, uint8_t mac4_out[4]);
int farm_sec_on_cmd(uint32_t src_id, uint32_t my_id, uint32_t target_id, uint8_t action,
                    uint32_t ctr, const uint8_t mac4[4], int *want_ack_out, int *do_wipe_out);
void farm_sec_on_ack(uint32_t src_id, uint8_t action, uint32_t ctr);
void farm_sec_wipe_execute(uint8_t *saved_x_base);	// zeroizes FCV6 secrets/logs + saved.x[67..99] + crypt RAM
int farm_sec_take_wipe_reboot(void);
void farm_sec_info(farm_sec_info_t *out);

// ---- 36. Base VHF<->UHF Farm Bridge (1.8-homestead19) ----
#define FARM_BRIDGE_DWELL_MS 1500u
#define FARM_BRIDGE_HANG_MS  1500u
#define FARM_BRIDGE_DEDUP_N  16

typedef struct {
	uint8_t  on;
	uint8_t  vhf_idx;		// 0=VHF1 (default), 1=VHF2
	uint8_t  uhf_idx;		// 2=UHF1 , 3=UHF2
	uint8_t  cur_side;		// 0=VHF, 1=UHF
	uint8_t  queued;
	uint32_t bridged_cnt;
	uint32_t dedup_drops;
} farm_bridge_info_t;

void farm_bridge_reset(void);
void farm_bridge_set(int on, uint8_t vhf_idx, uint8_t uhf_idx);
int farm_bridge_is_on(void);
uint8_t farm_bridge_vhf_idx(void);
uint8_t farm_bridge_uhf_idx(void);
int farm_bridge_tick(uint32_t dt_ms, int busy, uint8_t *want_ch_idx_out);
int farm_bridge_enqueue_data(uint32_t orig_src, uint32_t orig_dst, int is_group, uint32_t msg_id,
                             int is_distress, int is_duress, const uint8_t *inner, uint8_t inner_len,
                             uint8_t rx_ch_idx);
int farm_bridge_pop_data(uint8_t *target_ch_idx_out, farm_mesh_tx_t *tx_out);
int farm_bridge_vrelay_target_ch(uint8_t rx_ch_idx);	// returns opposite ch idx (0..3) or -1 if bridge inactive
void farm_bridge_info(farm_bridge_info_t *out);

// ---- 37. Base NOAA 1050 Hz Weather Alert Watch (1.8-homestead19: WXE) ----
// Note: SAME/EAS FSK decoding skipped to keep flash/RAM tight; 1050 Hz WAT Goertzel detector used.
#define FARM_NOAA_N          7
#define FARM_WX_DWELL_MS     2500u	// normal short NOAA dwell
#define FARM_WX_EXT_MS       6000u	// extended dwell when partial 1050 Hz tone heard
#define FARM_WX_CONFIRM_MS   3000u	// sustained 1050 Hz tone required to trigger alert
#define FARM_WX_RATELIM_MS   900000u	// 15 min rate limit between fleet WX ALERT broadcasts
#define FARM_WX_REPEATS      3u
#define FARM_WX_REP_MS       1200u
extern const uint32_t farm_noaa_hz[FARM_NOAA_N];	// 162.400..162.550 MHz

typedef struct {
	uint8_t  on;
	uint8_t  ch_idx;		// 0..6 (default 6 = 162.550 MHz)
	uint8_t  iv_min;		// default 5 min
	uint8_t  dwelling;		// 1 = currently tuned to NOAA
	uint16_t tone_ms;		// accumulated sustained 1050 Hz ms
	uint32_t alerts_sent;
	uint8_t  rx_alert_active;
	uint8_t  rx_noaa_idx;
	uint32_t rx_from_id;
} farm_wx_info_t;

void farm_wx_reset(void);
void farm_wx_set(int on, uint8_t ch_idx, uint8_t iv_min);
int farm_wx_is_on(void);
uint8_t farm_wx_ch_idx(void);
uint8_t farm_wx_iv_min(void);
int farm_wx_goertzel_detect(const int16_t *pcm, int n, int sample_rate);	// 1 if pure 1050 Hz WAT dominates block
int farm_wx_feed_pcm(const int16_t *pcm, int n, int sample_rate, uint32_t now_ms);	// returns 1 when >=3s confirmed & not rate-limited
void farm_wx_tick(uint32_t dt_ms, int farm_busy, uint32_t now_ms,
                  int *dwell_active_out, uint32_t *noaa_hz_out, int *tx_alert_due_out, uint8_t *seq_out);
int farm_wx_on_alert(uint32_t src_id, uint8_t seq, uint8_t noaa_idx);
int farm_wx_take_rx_alert(uint32_t *from_id_out, uint8_t *noaa_idx_out);
void farm_wx_info(farm_wx_info_t *out);
