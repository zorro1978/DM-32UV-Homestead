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
