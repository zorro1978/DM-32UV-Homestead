// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32 (1.8-homestead14): Farm Tools app (Full Field Suite)
#include "farm_view.h"
#include "board.h"
#include "boot.h"
#include "chrome.h"
#include "contacts.h"
#include "dmr.h"
#include "farm.h"
#include "fonts.h"
#include "format.h"
#include "geo.h"
#include "gfx.h"
#include "gps.h"
#include "overlay.h"
#include "preferences.h"
#include "radio.h"
#include "route.h"
#include "ui.h"
#include "voice.h"
#include <string.h>

enum {
	FV_MENU = 0,
	FV_LINK,
	FV_GEOFENCE,
	FV_BREADCRUMBS,
	FV_DISTRESS,
	FV_WAYPOINTS,
	FV_WP_GUIDE,
	FV_WP_SEND,
	FV_DAYLIGHT,
	FV_ECHO,
	FV_NIGHT,
	FV_ACTIVITY,
	FV_WATCH,
	FV_COV,
	FV_FIND_PICK,
	FV_FIND_LIVE,
	FV_STAT_PICK,
	FV_STAT_SEND,
	FV_REPLAY,
	FV_BATTERY,
	FV_GUARD,
	FV_RFI,
	FV_HOMING,
	FV_MOVE,
	FV_SPEED,
	FV_RANGE,
	FV_EMCON,
	FV_ROT,
	FV_DF,
	FV_DURESS_PIN,
};

#define FV_MENU_N 25
#define FV_MENU_VIS 6

static uint8_t fv_mode;
static int fv_sel, fv_top;
static int fv_tgt_sel;
static int fv_wp_sel;
static int fv_bc_sel;
static int fv_act_sel, fv_act_top;
static int fv_gf_row;			// 0=Enable, 1=Center, 2=Radius, 3=Trigger
static uint8_t fv_iv_idx = 2;		// 0=Off, 1=15m, 2=30m, 3=60m
static uint32_t fv_pick_id;
static uint8_t fv_find_mute;
static uint8_t fv_cov_clr_arm;
static uint32_t fv_cov_clr_ms;
static uint32_t fv_live_ms;
static uint32_t fv_alert_toast_ms;
static uint32_t fv_distress_alarm_ms;
static uint32_t fv_distress_hold_ms;
static uint32_t fv_night_poll_ms;
static uint32_t fv_fev_seq;
static uint8_t fv_pin_guide_slot = 0xFF;
static uint8_t fv_move_sel;
static uint8_t fv_spd_row;
static uint8_t fv_rng_row;
static uint8_t fv_rng_typing;
static uint16_t fv_rng_deg_buf;
static uint8_t fv_rng_deg_cnt;
static uint8_t fv_df_typing;
static uint16_t fv_df_deg_buf;
static uint8_t fv_df_deg_cnt;
static uint8_t fv_dpin_cnt;
static char fv_dpin_buf[5];
static uint32_t fv_copy_hold_ms;
static uint8_t fv_copy_duress_armed;
static uint32_t fv_duress_cancel_ms;
static uint32_t fv_rng_banner_ms;
static uint32_t fv_rfi_banner_ms;

static const uint32_t iv_ms[4] = { 0, 15u * 60000u, 30u * 60000u, 60u * 60000u };
static const char *const iv_lbl[4] = { "Off", "15m", "30m", "60m" };

typedef struct { uint32_t id; char name[18]; } tgt_t;
static int collect_targets(tgt_t *out, int maxn)
{
	int n = 0;
	if (!radio_digital() && n < maxn) {
		out[n].id = FARM_UV32_TARGET_ID;
		strcpy(out[n].name, "UV-32 (FM TEXT)");
		n++;
	}
	int cn = contacts_count();
	for (int i = 0; i < cn && n < maxn; i++) {
		contact_t c;
		if (!contacts_get(i, &c) || !c.priv || !c.id || c.id == radio_dmr_id_now()) continue;
		int dup = 0;
		for (int j = 0; j < n; j++) if (out[j].id == c.id) { dup = 1; break; }
		if (dup) continue;
		out[n].id = c.id;
		if (c.name[0]) { strncpy(out[n].name, c.name, 17); out[n].name[17] = 0; }
		else put_caller(out[n].name, c.id, 0);
		n++;
	}
	if (dmr_last.src && dmr_last.src != radio_dmr_id_now() && n < maxn) {
		int dup = 0;
		for (int j = 0; j < n; j++) if (out[j].id == dmr_last.src) { dup = 1; break; }
		if (!dup) {
			out[n].id = dmr_last.src;
			put_caller(out[n].name, dmr_last.src, 0);
			n++;
		}
	}
	if (radio_digital() && n < maxn) {
		out[n].id = FARM_UV32_TARGET_ID;
		strcpy(out[n].name, "UV-32 (FM TEXT)");
		n++;
	}
	return n;
}

static void put_signed(char *out, int v)
{
	char *p = out;
	if (v < 0) { *p++ = '-'; v = -v; }
	p = put_u(p, (uint32_t)v, 1, ' ');
	*p = 0;
}

static void put_mi10(char *out, uint16_t mi10)
{
	char *p = put_u(out, (uint32_t)(mi10 / 10u), 1, ' ');
	*p++ = '.';
	*p++ = (char)('0' + (mi10 % 10u));
	*p = 0;
}

static void put_hhmm(char *out, uint8_t h, uint8_t m)
{
	char *p = put_u(out, h, 2, '0');
	*p++ = ':';
	put_u(p, m, 2, '0');
}

static void put_age_short(char *out, uint32_t age_ms)
{
	uint32_t s = age_ms / 1000u;
	if (s < 60u) { char *p = put_u(out, s, 1, ' '); put_s(p, "s"); return; }
	uint32_t m = s / 60u;
	if (m < 60u) { char *p = put_u(out, m, 1, ' '); put_s(p, "m"); return; }
	uint32_t h = m / 60u;
	char *p = put_u(out, h, 1, ' '); put_s(p, "h");
}

static void farm_soft_chime(int f1, int f2)
{
	if (farm_night_is_active()) {
		beep_tone(900, 22);
		beep_done();
		return;
	}
	beep_tone((uint32_t)f1, 55);
	if (f2 > 0) beep_tone((uint32_t)f2, 75);
	beep_done();
}

static void apply_night_backlight(int active)
{
	int dim_off = ui_setting(SET_DIM)->v == 2;
	if (active) {
		backlight_set(12, 4, dim_off);
	} else {
		static const uint8_t lv[] = { 100, 75, 50, 25 };
		backlight_set(lv[ui_setting(SET_BRIGHT)->v % 4], 6, dim_off);
	}
	backlight(1);
}

static int current_tz_offset_min(void)
{
	if (gps.tod_ok && (rv.hour || rv.minute)) {
		int diff = ((int)rv.hour * 60 + rv.minute) - ((int)gps.hour * 60 + gps.minute);
		if (diff < -720) diff += 1440;
		if (diff > 840) diff -= 1440;
		return diff;
	}
	int z = ui_setting(SET_TZ)->v;
	return tz_off(z < NTZ ? z : 8);
}

#define FV_SEL   RGB(30, 90, 160)
#define FV_BLACK RGB(0, 0, 0)
#define FV_DARKRED RGB(140, 18, 18)

static void draw_softkeys(const char *l, const char *r)
{
	gfx_fill(0, 286, SAFE_W, 34, C_BG);
	gfx_fill(0, 286, SAFE_W, 1, C_SEP);
	if (l && l[0]) gfx_text(&f_small, 12, 291, l, C_TEXT, C_BG);
	if (r && r[0]) gfx_text(&f_small, SAFE_W - 12 - gfx_text_w(&f_small, r), 291, r, C_TEXT, C_BG);
}

static void draw_header_box(const char *title, const char *sub)
{
	if (!ui_app_repainting()) gfx_fill(0, 0, SAFE_W, 286, C_BG);	// 1.8-homestead17b: no full clear on a live repaint (the flicker)
	app_title(title);
	if (sub && sub[0]) {
		gfx_text(&f_tiny, 10, 52, sub, C_DIM, C_BG);
		gfx_fill(0, 65, SAFE_W, 1, C_SEP);
	}
}

static void draw_menu(void)
{
	static const char *const items[FV_MENU_N] = {
		"Voice Replay", "Battery Diag", "Fleet Guard", "RFI Watch", "Live Homing",
		"Link Check", "Geofence", "Breadcrumbs", "Distress",
		"Waypoints", "Daylight", "Echo Test", "Night Mode",
		"Activity Log", "Check-In Watch", "Coverage Map", "Find Radio", "Status Ping",
		"Fleet Move", "Speed Watch", "Range HOT/COLD", "EMCON (Dark)", "Ch Rotation", "DF Fix (3-Brg)", "Duress PIN"
	};
	if (fv_sel < fv_top) fv_top = fv_sel;
	if (fv_sel >= fv_top + FV_MENU_VIS) fv_top = fv_sel - FV_MENU_VIS + 1;

	char sub[40], *sp = put_s(sub, "1.8-homestead3  ");
	sp = put_u(sp, (uint32_t)(fv_sel + 1), 1, ' ');
	sp = put_s(sp, "/");
	sp = put_u(sp, FV_MENU_N, 1, ' ');
	if (farm_night_is_active()) put_s(sp, "  NIGHT");
	draw_header_box("Farm Tools", sub);

	uint32_t wid = 0, wiv = 0, wrem = 0; int wst = 0;
	farm_watch_get(&wid, &wiv, &wrem, &wst);
	const farm_gf_cfg_t *gf = farm_gf_cfg();
	const farm_link_t *lk = farm_link_state();

	for (int row = 0; row < FV_MENU_VIS; row++) {
		int i = fv_top + row;
		if (i >= FV_MENU_N) break;
		int y = 70 + row * 35;
		int sel = (i == fv_sel);
		color_t bg = sel ? FV_SEL : C_CARD;
		color_t fg = sel ? C_WHITE : C_TEXT;
		gfx_fill(8, y, SAFE_W - 16, 31, bg);
		gfx_text(&f_small, 14, y + 7, items[i], fg, bg);

		char r[20] = "";
		color_t rc = sel ? C_CYAN : C_DIM;
		switch (i) {
		case 0: {
			farm_replay_info_t ri; farm_replay_info(&ri);
			if (ri.playing) { strcpy(r, "PLAY"); rc = C_GREEN; }
			else if (ri.count) {
				uint32_t s10 = (uint32_t)ri.count / 5u;
				char *q = put_u(r, s10 / 10u, 1, ' '); *q++ = '.'; *q++ = (char)('0' + (s10 % 10u)); put_s(q, "s");
				rc = C_CYAN;
			} else strcpy(r, "Empty");
			break;
		}
		case 1: {
			const farm_batt_t *bt = farm_batt_state();
			if (bt->valid) {
				strcpy(r, farm_batt_status_label(bt->status));
				rc = bt->status == FARM_BATT_WEAK ? C_RED : bt->status == FARM_BATT_COLD ? C_ORANGE : C_GREEN;
			} else strcpy(r, bt->auto_stepdown ? "Auto" : "Off");
			break;
		}
		case 2: {
			const farm_guard_t *gd = farm_guard_state();
			if (gd->unauth_cnt || gd->replay_cnt) {
				char *q = put_u(r, (uint32_t)(gd->unauth_cnt + gd->replay_cnt), 1, ' '); put_s(q, "!");
				rc = C_RED;
			} else { strcpy(r, gd->enabled ? "ON" : "Off"); if (gd->enabled) rc = C_GREEN; }
			break;
		}
		case 3: {
			const farm_rfi_t *rf2 = farm_rfi_state();
			if (rf2->alert_active) { strcpy(r, "JAM!"); rc = C_RED; }
			else { strcpy(r, rf2->enabled ? "ON" : "Off"); if (rf2->enabled) rc = C_GREEN; }
			break;
		}
		case 4: {
			const farm_homing_t *hm = farm_homing_state();
			if (hm->active) { strcpy(r, hm->arrived ? "HERE!" : "LIVE"); rc = C_GREEN; }
			else strcpy(r, "Track");
			break;
		}
		case 5:
			if (lk->state == FARM_LINK_OK) { put_signed(r, lk->local_rssi); put_s(r + strlen(r), "dB"); rc = C_GREEN; }
			else strcpy(r, "1-Tap");
			break;
		case 6:
			if (gf->enabled) { strcpy(r, farm_gf_radii_lbl[gf->radius_idx]); rc = C_GREEN; }
			else strcpy(r, "Off");
			break;
		case 7: {
			char *q = put_u(r, (uint32_t)farm_bc_count_ids(), 1, ' '); put_s(q, " id");
			break;
		}
		case 8:
			if (farm_distress_tx_active() || farm_distress_rx_active(0, 0, 0)) { strcpy(r, "ACTIVE!"); rc = C_RED; }
			else strcpy(r, "Hold OK");
			break;
		case 9: {
			char *q = put_u(r, (uint32_t)farm_wp_count(), 1, ' '); put_s(q, "/6");
			break;
		}
		case 10: strcpy(r, "Sun"); break;
		case 11:
			strcpy(r, farm_echo_is_on() ? "ON" : "Off");
			if (farm_echo_is_on()) rc = C_GREEN;
			break;
		case 12: {
			int nm = farm_night_get_mode();
			strcpy(r, nm == FARM_NIGHT_ON ? "On" : nm == FARM_NIGHT_AUTO ? "Auto" : "Off");
			if (farm_night_is_active()) rc = C_ORANGE;
			break;
		}
		case 13: {
			char *q = put_u(r, (uint32_t)farm_act_count(), 1, ' '); put_s(q, " ev");
			break;
		}
		case 14:
			if (!wid || !wiv) strcpy(r, "Off");
			else if (wst == FARM_WATCH_MISSED) { strcpy(r, "MISSED!"); rc = C_RED; }
			else { char *q = put_u(r, (wrem + 59999u) / 60000u, 1, ' '); put_s(q, "m"); rc = C_GREEN; }
			break;
		case 15: {
			char *q = put_u(r, farm_cov_total_samples(), 1, ' '); put_s(q, " pts");
			break;
		}
		case 16:
			strcpy(r, farm_find_active() ? "Active" : "Beacon");
			if (farm_find_active()) rc = C_GREEN;
			break;
		case 18: {
			const farm_move_t *mv = farm_move_state();
			if (mv->active) { strcpy(r, farm_ch_name[mv->target_idx & 3u]); rc = C_YELLOW; }
			else strcpy(r, "WXQ");
			break;
		}
		case 19: {
			uint8_t lim = farm_speed_get_limit();
			if (lim) { char *q = put_u(r, lim, 1, ' '); put_s(q, "mph"); rc = C_GREEN; }
			else strcpy(r, "Off");
			break;
		}
		case 20: {
			const farm_range_t *rg = farm_range_state();
			if (rg->hot) { strcpy(r, "HOT!"); rc = C_RED; }
			else strcpy(r, "COLD");
			break;
		}
		case 21:
			strcpy(r, farm_emcon_is_on() ? "DARK" : "Off");
			if (farm_emcon_is_on()) rc = C_RED;
			break;
		case 22: {
			uint8_t rp = farm_rot_get_period();
			if (rp) { char *q = put_u(r, rp, 1, ' '); put_s(q, "m"); rc = C_YELLOW; }
			else strcpy(r, "Off");
			break;
		}
		case 23: {
			char *q = put_u(r, (uint32_t)farm_df_count(), 1, ' '); put_s(q, "/3");
			break;
		}
		case 24:
			strcpy(r, farm_duress_pin_is_set() ? "Set" : "Off");
			if (farm_duress_pin_is_set()) rc = C_ORANGE;
			break;
		default:
			strcpy(r, "1-Key");
			break;
		}
		int rw = gfx_text_w(&f_tiny, r);
		gfx_text(&f_tiny, SAFE_W - 14 - rw, y + 10, r, rc, bg);
	}
	draw_softkeys("Select", "Back");
}

// ---- Feature 1: Silent 1-Tap Link Check ----
static void draw_link(void)
{
	tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
	if (fv_tgt_sel >= nt) fv_tgt_sel = nt ? nt - 1 : 0;
	draw_header_box("Link Check", "Silent RF probe (0 audio on RX)");

	// Anchor selector
	gfx_text(&f_tiny, 10, 70, "Anchor radio (Up/Dn):", C_DIM, C_BG);
	gfx_fill(8, 86, SAFE_W - 16, 32, FV_SEL);
	if (nt > 0) {
		char lb[32], *p = put_s(lb, tgts[fv_tgt_sel].name);
		p = put_s(p, " ("); p = put_u(p, tgts[fv_tgt_sel].id, 1, ' '); put_s(p, ")");
		gfx_text(&f_small, 14, 93, lb, C_WHITE, FV_SEL);
	} else {
		gfx_text(&f_small, 14, 93, "No private contacts", C_ORANGE, FV_SEL);
	}

	// Status / Result Card
	const farm_link_t *lk = farm_link_state();
	gfx_fill(8, 128, SAFE_W - 16, 136, C_CARD);
	if (lk->state == FARM_LINK_WAIT) {
		gfx_text_c(&f_med, SAFE_W / 2, 152, "PROBING...", C_CYAN, C_CARD);
		char nm[24]; put_caller(nm, lk->target_id, 0);
		gfx_text_c(&f_small, SAFE_W / 2, 186, nm, C_TEXT, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 214, "Waiting for silent ACK", C_DIM, C_CARD);
	} else if (lk->state == FARM_LINK_OK) {
		gfx_text_c(&f_big, SAFE_W / 2, 136, "LINK OK", C_GREEN, C_CARD);
		char ln[40], rx[8], tx[8];
		put_signed(rx, lk->local_rssi);
		put_signed(tx, lk->remote_rssi);
		char *p = put_s(ln, "RX "); p = put_s(p, rx); p = put_s(p, " / TX "); p = put_s(p, tx); put_s(p, " dBm");
		gfx_text_c(&f_small, SAFE_W / 2, 174, ln, C_WHITE, C_CARD);

		char wh[40] = "";
		put_where(wh, lk->target_id);
		char mot[20] = "";
		if (lk->has_gps || lk->spd_mph || lk->hdg16 < 16) farm_motion_fmt(mot, lk->spd_mph, lk->hdg16);
		char sub[48] = "", *sp = sub;
		if (wh[0]) sp = put_s(sp, wh);
		if (wh[0] && mot[0]) sp = put_s(sp, "  ");
		if (mot[0]) put_s(sp, mot);
		gfx_text_c(&f_tiny, SAFE_W / 2, 204, sub[0] ? sub : "No GPS fix on peer", C_CYAN, C_CARD);
		if (lk->batt_pct <= 100) {
			char bs[28], *bp = put_s(bs, "Peer Batt: ");
			bp = put_u(bp, lk->batt_pct, 1, ' '); bp = put_s(bp, "%");
			if (lk->batt_weak) put_s(bp, " WEAK!");
			gfx_text_c(&f_tiny, SAFE_W / 2, 226, bs, lk->batt_weak || lk->batt_pct < 20 ? C_RED : C_GREEN, C_CARD);
		} else {
			gfx_text_c(&f_tiny, SAFE_W / 2, 232, "Press OK or 1 to re-check", C_DIM, C_CARD);
		}
	} else if (lk->state == FARM_LINK_NONE) {
		gfx_text_c(&f_big, SAFE_W / 2, 144, "NO LINK", C_RED, C_CARD);
		char nm[32], *p = put_s(nm, "No reply: ");
		put_caller(p, lk->target_id, 0);
		gfx_text_c(&f_small, SAFE_W / 2, 184, nm, C_ORANGE, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 218, "Press OK or 1 to retry", C_DIM, C_CARD);
	} else {
		gfx_text_c(&f_med, SAFE_W / 2, 158, "READY", C_DIM, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 194, "Press OK or 1 to send probe", C_TEXT, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 214, "Target stays 100% silent", C_DIM, C_CARD);
	}
	draw_softkeys("Ping", "Back");
}

// ---- Feature 2: GPS Geofence / Arrival Alert ----
static void draw_geofence(void)
{
	const farm_gf_cfg_t *gf = farm_gf_cfg();
	draw_header_box("Geofence", "OK: change   *: Set Here (GPS)");

	const char *trig_lbl[3] = { "Arrive", "Leave", "Both" };
	char center_lbl[24];
	if (gf->mode == FARM_GF_MODE_FOLLOW) strcpy(center_lbl, "Follow Me");
	else if (gf->mode >= 2 && gf->mode < 2 + FARM_WP_N) {
		int s = gf->mode - 2;
		char *p = put_s(center_lbl, farm_wp_names[s]);
		if (!farm_wp_get(s)->valid) put_s(p, " (empty)");
	} else strcpy(center_lbl, gf->has_wp ? "Saved GPS" : "Not set");

	const char *labels[4] = { "Geofence", "Center", "Radius", "Alert On" };
	const char *vals[4] = {
		gf->enabled ? "ON" : "Off",
		center_lbl,
		farm_gf_radii_lbl[gf->radius_idx],
		trig_lbl[gf->trigger]
	};

	for (int i = 0; i < 4; i++) {
		int y = 70 + i * 36;
		int sel = (i == fv_gf_row);
		color_t bg = sel ? FV_SEL : C_CARD;
		gfx_fill(8, y, SAFE_W - 16, 32, bg);
		gfx_text(&f_small, 14, y + 8, labels[i], sel ? C_WHITE : C_TEXT, bg);
		color_t vc = (i == 0 && gf->enabled) ? C_GREEN : (sel ? C_CYAN : C_DIM);
		int vw = gfx_text_w(&f_small, vals[i]);
		gfx_text(&f_small, SAFE_W - 14 - vw, y + 8, vals[i], vc, bg);
	}

	// Last event & tracked count card
	gfx_fill(8, 220, SAFE_W - 16, 56, C_CARD);
	farm_gf_ev_t ev;
	if (farm_gf_last_event(&ev)) {
		char ln[44], nm[18], ms[10];
		put_caller(nm, ev.id, 0);
		put_mi10(ms, ev.mi10);
		char *p = put_s(ln, "Last: "); p = put_s(p, nm);
		p = put_s(p, ev.arrived ? " arrived " : " left ");
		p = put_s(p, ms); put_s(p, "mi");
		gfx_text(&f_tiny, 14, 228, ln, ev.arrived ? C_GREEN : C_ORANGE, C_CARD);
	} else {
		gfx_text(&f_tiny, 14, 228, "Last: None yet", C_DIM, C_CARD);
	}
	char tr[36], *tp = put_s(tr, "Tracked radios: ");
	tp = put_u(tp, (uint32_t)farm_gf_tracked_count(), 1, ' ');
	put_s(tp, "  (* Save GPS)");
	gfx_text(&f_tiny, 14, 250, tr, C_DIM, C_CARD);
	draw_softkeys("Change", "Back");
}

// ---- Feature 3: Last-5 Breadcrumb Trail ----
static void draw_breadcrumbs(void)
{
	int nids = farm_bc_count_ids();
	if (fv_bc_sel >= nids) fv_bc_sel = nids ? nids - 1 : 0;
	draw_header_box("Breadcrumbs", "Up/Dn: switch radio (last 5)");

	if (!nids) {
		gfx_fill(8, 100, SAFE_W - 16, 90, C_CARD);
		gfx_text_c(&f_small, SAFE_W / 2, 126, "No GPS trails yet", C_DIM, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 154, "Logs fixes from Pings/Calls", C_DIM, C_CARD);
		draw_softkeys("", "Back");
		return;
	}

	uint32_t id = farm_bc_id_at(fv_bc_sel);
	char hdr[36], nm[18];
	put_caller(nm, id, 0);
	int mdir = 0;
	char *hp = put_s(hdr, nm);
	if (farm_bc_move_dir(id, &mdir)) {
		hp = put_s(hp, "  Moving "); put_s(hp, farm_dir8[mdir]);
	} else {
		uint8_t spd = 0, hdg = 0xFF;
		if (farm_motion_get(id, &spd, &hdg)) {
			hp = put_s(hp, "  "); farm_motion_fmt(hp, spd, hdg);
		} else put_s(hp, "  Stationary");
	}
	gfx_fill(8, 70, SAFE_W - 16, 30, FV_SEL);
	gfx_text(&f_small, 14, 77, hdr, C_WHITE, FV_SEL);

	farm_bc_pt_t pts[FARM_BC_PTS];
	int np = farm_bc_get(id, pts);
	uint32_t now = radio_farm_ms();
	for (int i = 0; i < np; i++) {
		int y = 108 + i * 33;
		color_t bg = (i & 1) ? C_BG : C_CARD;
		gfx_fill(8, y, SAFE_W - 16, 29, bg);
		char age[10]; put_age_short(age, now >= pts[i].t_ms ? now - pts[i].t_ms : 0u);
		gfx_text(&f_tiny, 14, y + 8, age, C_CYAN, bg);

		char dist[24] = "No my GPS";
		if (gps.fix) {
			uint32_t m = geo_metres_e5(gps.lat_e5, gps.lon_e5, pts[i].lat_e5, pts[i].lon_e5);
			int b = geo_bearing_e5(gps.lat_e5, gps.lon_e5, pts[i].lat_e5, pts[i].lon_e5);			char ms[10]; put_mi10(ms, (uint16_t)((m * 10u + 804u) / 1609u));
			char *p = put_s(dist, ms); p = put_s(p, "mi "); put_s(p, farm_dir8[((b + 22) / 45) & 7]);
		}
		gfx_text(&f_small, 54, y + 6, dist, C_WHITE, bg);

		char rs[10]; put_signed(rs, pts[i].rssi); put_s(rs + strlen(rs), "dB");
		int rw = gfx_text_w(&f_tiny, rs);
		gfx_text(&f_tiny, SAFE_W - 14 - rw, y + 8, rs, C_DIM, bg);
	}
	draw_softkeys("Next", "Back");
}

// ---- Feature 4: Encrypted Distress Burst ----
static void draw_distress(void)
{
	int act = 0; uint32_t rem = 0, txc = 0, ackby = 0;
	farm_distress_tx_state(&act, &rem, &txc, &ackby);
	draw_header_box("Distress Burst", "AES-256 Encrypted + High Power");

	if (act) {
		gfx_fill(8, 72, SAFE_W - 16, 124, FV_DARKRED);
		gfx_text_c(&f_big, SAFE_W / 2, 82, "DISTRESS ON", C_WHITE, FV_DARKRED);
		char ln[36], *p = put_s(ln, "Next burst: ");
		p = put_u(p, (rem + 999u) / 1000u, 1, ' ');
		p = put_s(p, "s  (#"); p = put_u(p, txc, 1, ' '); put_s(p, ")");
		gfx_text_c(&f_small, SAFE_W / 2, 122, ln, C_YELLOW, FV_DARKRED);
		gfx_text_c(&f_tiny, SAFE_W / 2, 150, "TX Power forced HIGH (auto 30s)", C_WHITE, FV_DARKRED);
		gfx_text_c(&f_tiny, SAFE_W / 2, 170, gps.fix ? "Live GPS attached" : "No GPS fix yet", C_CYAN, FV_DARKRED);

		// Cancel hold bar
		int pct = (int)(fv_distress_hold_ms * 100u / 2000u);
		if (pct > 100) pct = 100;
		gfx_fill(16, 212, SAFE_W - 32, 22, C_CARD);
		if (pct > 0) gfx_fill(16, 212, ((SAFE_W - 32) * pct) / 100, 22, C_ORANGE);
		gfx_text_c(&f_tiny, SAFE_W / 2, 244, "Hold BACK 2s to cancel", C_ORANGE, C_BG);
		draw_softkeys("Send Now", "Hold Back");
		return;
	}

	if (ackby) {
		gfx_fill(8, 72, SAFE_W - 16, 92, C_CARD);
		gfx_text_c(&f_med, SAFE_W / 2, 84, "DISTRESS ACKED", C_GREEN, C_CARD);
		char nm[32], *p = put_s(nm, "Confirmed by: ");
		put_caller(p, ackby, 0);
		gfx_text_c(&f_small, SAFE_W / 2, 122, nm, C_WHITE, C_CARD);
	} else {
		gfx_fill(8, 72, SAFE_W - 16, 92, C_CARD);
		gfx_text_c(&f_med, SAFE_W / 2, 84, "STANDBY", C_TEXT, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 118, "Forces HIGH power & broadcasts", C_DIM, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 136, "encrypted GPS SOS every 30s", C_DIM, C_CARD);
	}

	// Arm hold progress bar
	int pct = (int)(fv_distress_hold_ms * 100u / 2000u);
	if (pct > 100) pct = 100;
	gfx_fill(16, 186, SAFE_W - 32, 26, C_CARD);
	if (pct > 0) gfx_fill(16, 186, ((SAFE_W - 32) * pct) / 100, 26, C_RED);
	gfx_text_c(&f_small, SAFE_W / 2, 224, "Hold OK 2s to send DISTRESS", C_RED, C_BG);
	gfx_text_c(&f_tiny, SAFE_W / 2, 250, "Prevents pocket-dial false alarms", C_DIM, C_BG);
	draw_softkeys("Hold OK", "Back");
}

// ---- Feature 5 & 6: Saved Farm Waypoints + Guide Me Back + OTA Send Pin ----
static void draw_waypoints(void)
{
	draw_header_box("Farm Waypoints", "*=Save Here  2=Send Pin  #=Clr");
	for (int i = 0; i < FARM_WP_N; i++) {
		int y = 70 + i * 35;
		int sel = (i == fv_wp_sel);
		color_t bg = sel ? FV_SEL : C_CARD;
		gfx_fill(8, y, SAFE_W - 16, 31, bg);
		char lb[20], *p = put_u(lb, (uint32_t)(i + 1), 1, ' ');
		p = put_s(p, ". "); put_s(p, farm_wp_names[i]);
		gfx_text(&f_small, 14, y + 7, lb, sel ? C_WHITE : C_TEXT, bg);

		const farm_wp_t *w = farm_wp_get(i);
		char r[24] = "(empty)";
		color_t rc = C_DIM;
		if (w && w->valid) {
			if (gps.fix) {
				uint32_t m = geo_metres_e5(gps.lat_e5, gps.lon_e5, w->lat_e5, w->lon_e5);
				int b = geo_bearing_e5(gps.lat_e5, gps.lon_e5, w->lat_e5, w->lon_e5);
				char ms[10]; put_mi10(ms, (uint16_t)((m * 10u + 804u) / 1609u));
				char *q = put_s(r, ms); q = put_s(q, "mi "); put_s(q, farm_dir16[((b + 11) * 16 / 360) & 15]);
				rc = sel ? C_CYAN : C_GREEN;
			} else {
				strcpy(r, "Saved");
				rc = sel ? C_CYAN : C_TEXT;
			}
		}
		int rw = gfx_text_w(&f_tiny, r);
		gfx_text(&f_tiny, SAFE_W - 14 - rw, y + 10, r, rc, bg);
	}
	draw_softkeys("Guide", "Back");
}

static void draw_wp_guide(void)
{
	const farm_wp_t *w = farm_wp_get(fv_wp_sel);
	draw_header_box("Guide Me Back", farm_wp_names[fv_wp_sel]);
	gfx_fill(8, 74, SAFE_W - 16, 174, C_CARD);
	if (!w || !w->valid) {
		gfx_text_c(&f_med, SAFE_W / 2, 140, "EMPTY SLOT", C_ORANGE, C_CARD);
		draw_softkeys("", "Back");
		return;
	}
	if (gps.fix) {
		uint32_t m = geo_metres_e5(gps.lat_e5, gps.lon_e5, w->lat_e5, w->lon_e5);
		int b = geo_bearing_e5(gps.lat_e5, gps.lon_e5, w->lat_e5, w->lon_e5);
		char dstr[20], ms[10];
		put_mi10(ms, (uint16_t)((m * 10u + 804u) / 1609u));
		char *p = put_s(dstr, ms); put_s(p, " mi");
		gfx_text_c(&f_big, SAFE_W / 2, 92, dstr, C_GREEN, C_CARD);

		char bstr[24], *bp = put_s(bstr, farm_dir16[((b + 11) * 16 / 360) & 15]);
		bp = put_s(bp, "  ("); bp = put_u(bp, (uint32_t)b, 1, ' '); put_s(bp, " deg)");
		gfx_text_c(&f_med, SAFE_W / 2, 138, bstr, C_CYAN, C_CARD);
	} else {
		gfx_text_c(&f_med, SAFE_W / 2, 114, "Waiting for GPS", C_ORANGE, C_CARD);
	}
	char c1[28], c2[28];
	char *p1 = put_s(c1, "Lat: "); put_fix(p1, w->lat_e5, 5);
	char *p2 = put_s(c2, "Lon: "); put_fix(p2, w->lon_e5, 5);
	gfx_text_c(&f_tiny, SAFE_W / 2, 188, c1, C_DIM, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 208, c2, C_DIM, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 230, "Press 2 to Send Pin to radio", C_TEXT, C_CARD);
	draw_softkeys("Send Pin", "Back");
}

// ---- Feature 7: Offline GPS Daylight (Sunrise / Sunset / Last Light) ----
static void draw_daylight(void)
{
	draw_header_box("Daylight", "Offline Solar & Last Light");
	int32_t la = 0, lo = 0; int have_pos = 0;
	const char *src = "Live GPS";
	if (gps.fix) { la = gps.lat_e5; lo = gps.lon_e5; have_pos = 1; }
	else if (farm_wp_get(0)->valid) { la = farm_wp_get(0)->lat_e5; lo = farm_wp_get(0)->lon_e5; have_pos = 1; src = "Home Pin"; }

	farm_daylight_t dl;
	int ok = have_pos && gps.have_time &&
	         farm_daylight_calc(2000 + gps.year, gps.month, gps.day, gps.hour, gps.minute,
	                            current_tz_offset_min(), la, lo, &dl);
	if (!ok) {
		gfx_fill(8, 92, SAFE_W - 16, 110, C_CARD);
		gfx_text_c(&f_med, SAFE_W / 2, 122, "Waiting for GPS", C_ORANGE, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 158, "Needs GPS fix (or Home pin)", C_DIM, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 176, "plus GPS UTC date/time", C_DIM, C_CARD);
		draw_softkeys("", "Back");
		return;
	}

	// Countdown banner
	gfx_fill(8, 72, SAFE_W - 16, 56, C_CARD);
	char cd[36];
	if (dl.min_to_set > 0) {
		char *p = cd;
		if (dl.min_to_set >= 60) { p = put_u(p, (uint32_t)(dl.min_to_set / 60), 1, ' '); p = put_s(p, "h "); }
		p = put_u(p, (uint32_t)(dl.min_to_set % 60), 1, ' '); put_s(p, "m to sunset");
		gfx_text_c(&f_med, SAFE_W / 2, 82, cd, C_YELLOW, C_CARD);
		char cd2[36], *q = cd2;
		if (dl.min_to_dusk >= 60) { q = put_u(q, (uint32_t)(dl.min_to_dusk / 60), 1, ' '); q = put_s(q, "h "); }
		q = put_u(q, (uint32_t)(dl.min_to_dusk % 60), 1, ' '); put_s(q, "m to last light");
		gfx_text_c(&f_tiny, SAFE_W / 2, 110, cd2, C_CYAN, C_CARD);
	} else if (dl.min_to_dusk > 0) {
		char *p = put_u(cd, (uint32_t)dl.min_to_dusk, 1, ' '); put_s(p, "m to last light");
		gfx_text_c(&f_med, SAFE_W / 2, 82, cd, C_ORANGE, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 110, "Civil twilight", C_DIM, C_CARD);
	} else {
		gfx_text_c(&f_med, SAFE_W / 2, 82, "AFTER DARK", C_ORANGE, C_CARD);
		char cd2[36], *q = cd2;
		q = put_u(q, (uint32_t)(dl.min_to_rise / 60), 1, ' '); q = put_s(q, "h ");
		q = put_u(q, (uint32_t)(dl.min_to_rise % 60), 1, ' '); put_s(q, "m to sunrise");
		gfx_text_c(&f_tiny, SAFE_W / 2, 110, cd2, C_CYAN, C_CARD);
	}

	const char *lbl[3] = { "Sunrise", "Sunset", "Last Light (-6)" };
	uint8_t hh[3] = { dl.rise_h, dl.set_h, dl.dusk_h };
	uint8_t mm[3] = { dl.rise_m, dl.set_m, dl.dusk_m };
	color_t cols[3] = { C_YELLOW, C_ORANGE, C_CYAN };
	for (int i = 0; i < 3; i++) {
		int y = 138 + i * 38;
		gfx_fill(8, y, SAFE_W - 16, 33, C_CARD);
		gfx_text(&f_small, 14, y + 8, lbl[i], C_TEXT, C_CARD);
		char ts[8]; put_hhmm(ts, hh[i], mm[i]);
		int tw = gfx_text_w(&f_small, ts);
		gfx_text(&f_small, SAFE_W - 14 - tw, y + 8, ts, cols[i], C_CARD);
	}
	char foot[32], *fp = put_s(foot, "Source: "); put_s(fp, src);
	gfx_text(&f_tiny, 12, 260, foot, C_DIM, C_BG);
	draw_softkeys("", "Back");
}

// ---- Feature 9: Solo Auto-Echo Mode ----
static void draw_echo(void)
{
	int on = farm_echo_is_on();
	draw_header_box("Echo Test", "Solo antenna & coverage check");
	gfx_fill(8, 78, SAFE_W - 16, 86, C_CARD);
	gfx_text_c(&f_big, SAFE_W / 2, 92, on ? "ECHO: ON" : "ECHO: OFF", on ? C_GREEN : C_DIM, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 134, on ? "Replies with RX dBm after voice" : "Press OK to arm on desk radio", C_TEXT, C_CARD);

	gfx_fill(8, 176, SAFE_W - 16, 86, C_CARD);
	gfx_text(&f_tiny, 14, 186, "1. Arm on house/desk radio", C_DIM, C_CARD);
	gfx_text(&f_tiny, 14, 206, "2. Key up from field radio", C_DIM, C_CARD);
	gfx_text(&f_tiny, 14, 226, "3. House replies with RX dBm", C_DIM, C_CARD);
	gfx_text(&f_tiny, 14, 246, "(Auto-disarms on reboot)", C_CYAN, C_CARD);
	draw_softkeys(on ? "Turn Off" : "Arm Echo", "Back");
}

// ---- Feature 10: Auto-Sunset Night Mode ----
static void draw_night(void)
{
	int nm = farm_night_get_mode();
	int act = farm_night_is_active();
	draw_header_box("Night Mode", "Dim LCD + soft farm chimes");

	const char *opts[3] = { "Off", "On (Forced)", "Auto (Sunset)" };
	for (int i = 0; i < 3; i++) {
		int y = 76 + i * 42;
		int sel = (i == nm);
		color_t bg = sel ? FV_SEL : C_CARD;
		gfx_fill(8, y, SAFE_W - 16, 36, bg);
		gfx_text(&f_small, 16, y + 10, opts[i], sel ? C_WHITE : C_TEXT, bg);
		if (sel) {
			int tw = gfx_text_w(&f_tiny, "ACTIVE");
			gfx_text(&f_tiny, SAFE_W - 16 - tw, y + 12, "ACTIVE", C_GREEN, bg);
		}
	}

	gfx_fill(8, 210, SAFE_W - 16, 62, C_CARD);
	gfx_text(&f_small, 14, 218, act ? "State: NIGHT ACTIVE" : "State: Day (normal)", act ? C_ORANGE : C_DIM, C_CARD);
	gfx_text(&f_tiny, 14, 244, "DISTRESS alarm stays full volume!", C_RED, C_CARD);
	draw_softkeys("Cycle", "Back");
}

// ---- Feature 11: Missed Activity Log ----
static void draw_activity(void)
{
	int n = farm_act_count();
	if (fv_act_sel >= n) fv_act_sel = n ? n - 1 : 0;
	if (fv_act_sel < fv_act_top) fv_act_top = fv_act_sel;
	if (fv_act_sel >= fv_act_top + 6) fv_act_top = fv_act_sel - 5;
	draw_header_box("Activity Log", "OK: send COPY reply  *: clear");

	if (!n) {
		gfx_fill(8, 100, SAFE_W - 16, 84, C_CARD);
		gfx_text_c(&f_small, SAFE_W / 2, 126, "No farm activity yet", C_DIM, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 152, "Logs voice, pings, pins, SOS", C_DIM, C_CARD);
		draw_softkeys("", "Back");
		return;
	}

	uint32_t now = radio_farm_ms();
	for (int row = 0; row < 6; row++) {
		int i = fv_act_top + row;
		if (i >= n) break;
		const farm_act_t *a = farm_act_get(i);
		int y = 70 + row * 35;
		int sel = (i == fv_act_sel);
		color_t bg = sel ? FV_SEL : C_CARD;
		gfx_fill(8, y, SAFE_W - 16, 31, bg);

		char nm[16]; put_caller(nm, a->id, 0);
		nm[8] = 0;	// compact fit
		gfx_text(&f_tiny, 12, y + 9, nm, sel ? C_WHITE : C_TEXT, bg);

		color_t kc = a->kind == FARM_ACT_DISTRESS ? C_RED : sel ? C_YELLOW : C_CYAN;
		gfx_text(&f_tiny, 78, y + 9, farm_act_kind_label(a->kind), kc, bg);

		char r[20], age[8], rs[8];
		put_age_short(age, now >= a->t_ms ? now - a->t_ms : 0u);
		put_signed(rs, a->rssi);
		char *p = put_s(r, age); p = put_s(p, " "); put_s(p, rs);
		int rw = gfx_text_w(&f_tiny, r);
		gfx_text(&f_tiny, SAFE_W - 12 - rw, y + 9, r, C_DIM, bg);
	}
	draw_softkeys("Send COPY", "Back");
}

// ---- Existing homestead12 views (preserved 100%) ----
static void draw_watch(void)
{
	tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
	if (fv_tgt_sel >= nt) fv_tgt_sel = nt ? nt - 1 : 0;
	draw_header_box("Check-In Watch", "Up/Dn target  P1/P2 or 0-3");

	uint32_t wid = 0, wiv = 0, wrem = 0; int wst = 0;
	farm_watch_get(&wid, &wiv, &wrem, &wst);

	gfx_fill(8, 70, SAFE_W - 16, 46, C_CARD);
	char st[48];
	if (!wid || !wiv) {
		strcpy(st, "Status: Off");
		gfx_text(&f_small, 14, 75, st, C_DIM, C_CARD);
		gfx_text(&f_tiny, 14, 96, "Silent LRRP ping on timeout", C_DIM, C_CARD);
	} else {
		char nm[20]; put_caller(nm, wid, 0);
		if (wst == FARM_WATCH_MISSED) {
			char *q = put_s(st, "MISSED: "); put_s(q, nm);
			gfx_text(&f_small, 14, 75, st, C_RED, C_CARD);
			char wh[32] = ""; put_where(wh, wid);
			gfx_text(&f_tiny, 14, 96, wh[0] ? wh : "No GPS fix cached", C_ORANGE, C_CARD);
		} else {
			char *q = put_s(st, "Armed: "); put_s(q, nm);
			gfx_text(&f_small, 14, 75, st, C_GREEN, C_CARD);
			char ln[40], *p = put_s(ln, "Next ping: ");
			p = put_u(p, (wrem + 59999u) / 60000u, 1, ' ');
			put_s(p, " min");
			gfx_text(&f_tiny, 14, 96, ln, C_CYAN, C_CARD);
		}
	}

	gfx_text(&f_tiny, 10, 118, "Target radio:", C_DIM, C_BG);
	gfx_fill(8, 134, SAFE_W - 16, 36, FV_SEL);
	if (nt > 0) {
		char lb[32], *p = put_s(lb, tgts[fv_tgt_sel].name);
		p = put_s(p, " ("); p = put_u(p, tgts[fv_tgt_sel].id, 1, ' '); put_s(p, ")");
		gfx_text(&f_small, 14, 143, lb, C_WHITE, FV_SEL);
	} else {
		gfx_text(&f_small, 14, 143, "No private contacts", C_ORANGE, FV_SEL);
	}

	gfx_text(&f_tiny, 10, 182, "Interval (P1/P2 or 0-3):", C_DIM, C_BG);
	for (int i = 0; i < 4; i++) {
		int x = 8 + i * 52;
		int s = (i == (int)fv_iv_idx);
		color_t bg = s ? C_GREEN : C_CARD;
		color_t fg = s ? FV_BLACK : C_TEXT;
		gfx_fill(x, 200, 48, 32, bg);
		int tw = gfx_text_w(&f_small, iv_lbl[i]);
		gfx_text(&f_small, x + (48 - tw) / 2, 207, iv_lbl[i], fg, bg);
	}

	gfx_text(&f_tiny, 10, 246, "Voice RX or LRRP resets timer", C_DIM, C_BG);
	draw_softkeys("Apply", "Back");
}

static void draw_cov(void)
{
	farm_cov_init();
	char sub[40], *sp = put_s(sub, "Samples: ");
	sp = put_u(sp, farm_cov_total_samples(), 1, ' ');
	put_s(sp, "  (* clear)");
	draw_header_box("Coverage Map", sub);

	for (int s = 0; s < 8; s++) {
		int y = 68 + s * 26;
		color_t bg = (s & 1) ? C_BG : C_CARD;
		gfx_fill(4, y, SAFE_W - 8, 24, bg);
		gfx_text(&f_tiny, 6, y + 6, farm_dir8[s], C_WHITE, bg);

		const farm_cov_bucket_t *vb = farm_cov_bucket(s, FARM_BAND_VHF);
		const farm_cov_bucket_t *ub = farm_cov_bucket(s, FARM_BAND_UHF);
		char mid[40], *p = mid;
		if (vb->count) {
			int va = (int)(vb->rssi_sum / (int32_t)vb->count);
			char ns[8], ms[8]; put_signed(ns, va); put_mi10(ms, vb->max_mi10);
			p = put_s(p, "V"); p = put_s(p, ns); p = put_s(p, " "); p = put_s(p, ms); p = put_s(p, "m ");
		} else p = put_s(p, "V-- ");
		if (ub->count) {
			int ua = (int)(ub->rssi_sum / (int32_t)ub->count);
			char ns[8], ms[8]; put_signed(ns, ua); put_mi10(ms, ub->max_mi10);
			p = put_s(p, "U"); p = put_s(p, ns); p = put_s(p, " "); p = put_s(p, ms); p = put_s(p, "m");
		} else put_s(p, "U--");
		gfx_text(&f_tiny, 28, y + 6, mid, C_TEXT, bg);

		int diff = 0, best = farm_cov_best_band(s, &diff);
		char win[16] = "--"; color_t wc = C_DIM;
		if (best == FARM_BAND_UHF) {
			char *w = put_s(win, "UHF"); if (diff > 0) { *w++ = '+'; put_u(w, (uint32_t)diff, 1, ' '); } wc = C_GREEN;
		} else if (best == FARM_BAND_VHF) {
			char *w = put_s(win, "VHF"); if (diff > 0) { *w++ = '+'; put_u(w, (uint32_t)diff, 1, ' '); } wc = C_CYAN;
		} else if (best == 2) { strcpy(win, "TIE"); wc = C_YELLOW; }
		int ww = gfx_text_w(&f_tiny, win);
		gfx_text(&f_tiny, SAFE_W - 6 - ww, y + 6, win, wc, bg);
	}
	draw_softkeys("Clear *", "Back");
}

static void draw_target_pick(const char *title, const char *sub, const char *left_sk)
{
	tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
	if (fv_tgt_sel >= nt) fv_tgt_sel = nt ? nt - 1 : 0;
	draw_header_box(title, sub);
	if (!nt) {
		gfx_text_c(&f_small, SAFE_W / 2, 140, "No private contacts", C_ORANGE, C_BG);
		draw_softkeys("", "Back");
		return;
	}
	int top = fv_tgt_sel > 4 ? fv_tgt_sel - 4 : 0;
	for (int row = 0; row < 5 && top + row < nt; row++) {
		int i = top + row;
		int y = 74 + row * 40;
		int sel = (i == fv_tgt_sel);
		color_t bg = sel ? FV_SEL : C_CARD;
		gfx_fill(8, y, SAFE_W - 16, 35, bg);
		gfx_text(&f_small, 14, y + 9, tgts[i].name, sel ? C_WHITE : C_TEXT, bg);
		char idb[14]; put_u(idb, tgts[i].id, 1, ' ');
		int iw = gfx_text_w(&f_tiny, idb);
		gfx_text(&f_tiny, SAFE_W - 14 - iw, y + 12, idb, sel ? C_CYAN : C_DIM, bg);
	}
	draw_softkeys(left_sk, "Back");
}

static void draw_find_live(void)
{
	char nm[24]; put_caller(nm, farm_find_target(), 0);
	draw_header_box("Find Radio", nm);
	int rssi = -130, peak = -130; uint32_t pulses = 0, age = 0;
	farm_find_state(&rssi, &peak, &pulses, &age, radio_farm_ms());

	gfx_fill(8, 76, SAFE_W - 16, 94, C_CARD);
	if (pulses == 0) {
		gfx_text_c(&f_med, SAFE_W / 2, 98, "WAITING...", C_CYAN, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 134, "Listening for beacon pulses", C_DIM, C_CARD);
	} else {
		char rs[16]; put_signed(rs, rssi); put_s(rs + strlen(rs), " dBm");
		gfx_text_c(&f_big, SAFE_W / 2, 86, rs, C_GREEN, C_CARD);
		char pk[32], *p = put_s(pk, "Peak: ");
		char ps[10]; put_signed(ps, peak);
		p = put_s(p, ps); p = put_s(p, " dBm  #"); put_u(p, pulses, 1, ' ');
		gfx_text_c(&f_tiny, SAFE_W / 2, 136, pk, C_CYAN, C_CARD);
	}

	int pct = pulses ? ((rssi + 125) * 100) / 70 : 0;
	if (pct < 0) pct = 0;
	if (pct > 100) pct = 100;
	gfx_fill(12, 184, SAFE_W - 24, 24, C_CARD);
	int bw = ((SAFE_W - 24) * pct) / 100;
	color_t bc = pct > 65 ? C_GREEN : pct > 35 ? C_YELLOW : C_ORANGE;
	if (bw > 0) gfx_fill(12, 184, bw, 24, bc);
	gfx_text(&f_tiny, 12, 220, fv_find_mute ? "Audio: MUTED (0=unmute)" : "Audio: Rising pitch (0=mute)", C_DIM, C_BG);
	gfx_text(&f_tiny, 12, 240, "Back sends STOP to target", C_DIM, C_BG);
	draw_softkeys(fv_find_mute ? "Unmute" : "Mute 0", "Stop");
}

static void draw_stat_send(void)
{
	char nm[24]; put_caller(nm, fv_pick_id, 0);
	draw_header_box("Status Ping", nm);
	static const char *const opts[3] = { "1. COPY", "2. ON MY WAY", "3. CALL ME" };
	for (int i = 0; i < 3; i++) {
		int y = 84 + i * 52;
		gfx_fill(12, y, SAFE_W - 24, 42, C_CARD);
		gfx_text(&f_med, 22, y + 11, opts[i], C_WHITE, C_CARD);
	}
	gfx_text_c(&f_tiny, SAFE_W / 2, 248, "Attaches GPS + Speed/Heading", C_CYAN, C_BG);
	draw_softkeys("1 / 2 / 3", "Back");
}

void farm_open(void)
{
	farm_cov_init();
	fv_mode = FV_MENU;
	fv_sel = 0; fv_top = 0;
	fv_cov_clr_arm = 0;
	fv_distress_hold_ms = 0;
	farm_draw();
}

void farm_leave(void)
{
	if (farm_find_active()) {
		radio_send_find_beacon(farm_find_target(), 2);
		farm_find_stop();
	}
	fv_distress_hold_ms = 0;
}

void farm_ui_open_mode(int mode)
{
	farm_cov_init();
	fv_mode = (uint8_t)mode;
	farm_draw();
}

void farm_ui_open_link_check(uint32_t dst)
{
	if (!dst) return;
	farm_link_anchor_set(dst);
	ui_enter_app_view(A_FARM);
	fv_mode = FV_LINK;
	tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
	for (int i = 0; i < nt; i++) if (tgts[i].id == dst) { fv_tgt_sel = i; break; }
	if (!radio_send_link_check(dst)) ui_toast(radio_tx_why());
	farm_draw();
}

int farm_ui_send_status(uint32_t dst, uint8_t code)
{
	if (!radio_send_status_ping(dst, code)) { ui_toast(radio_tx_why()); return 0; }
	char w[48], nm[18]; put_caller(nm, dst, 0);
	char *p = put_s(w, "Sent "); p = put_s(p, farm_status_label(code));
	p = put_s(p, " -> "); put_s(p, nm);
	ui_toast(w);
	return 1;
}


// ---- 1.8-homestead14 Feature 1: Last-Call DMR Voice Replay ----
static void draw_replay(void)
{
	farm_replay_info_t ri;
	farm_replay_info(&ri);
	draw_header_box("Voice Replay", "Local AMBE+2 playback (0 RF TX)");
	gfx_fill(8, 72, SAFE_W - 16, 186, C_CARD);

	if (ri.count < FARM_REPLAY_MIN_FRAMES) {
		gfx_text_c(&f_med, SAFE_W / 2, 128, "NO RECORDING", C_DIM, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 166, "Auto-captures last 8.0s of", C_TEXT, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 186, "incoming DMR voice in RAM.", C_TEXT, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 214, "Home shortcut: press 0", C_CYAN, C_CARD);
		draw_softkeys("", "Back");
		return;
	}

	char nm[24];
	if (ri.caller_id) put_caller(nm, ri.caller_id, 0);
	else strcpy(nm, "Last Caller");
	gfx_text_c(&f_med, SAFE_W / 2, 86, nm, C_WHITE, C_CARD);

	uint32_t s10 = (uint32_t)ri.count / 5u;
	char dur[36], *p = put_u(dur, s10 / 10u, 1, ' ');
	*p++ = '.'; *p++ = (char)('0' + (s10 % 10u));
	p = put_s(p, "s  ("); p = put_u(p, ri.count, 1, ' '); put_s(p, " fr)");
	gfx_text_c(&f_small, SAFE_W / 2, 120, dur, C_CYAN, C_CARD);

	// Playback status & progress bar
	gfx_text_c(&f_small, SAFE_W / 2, 152, ri.playing ? "PLAYING..." : "READY", ri.playing ? C_GREEN : C_TEXT, C_CARD);
	int bw = SAFE_W - 44;
	gfx_fill(22, 182, bw, 16, C_BG);
	int fill = ri.count ? (int)((uint32_t)ri.play_idx * (uint32_t)bw / (uint32_t)ri.count) : 0;
	if (fill > bw) fill = bw;
	if (fill > 0) gfx_fill(22, 182, fill, 16, ri.playing ? C_GREEN : C_CYAN);

	char age[28] = "Captured ";
	uint32_t now = radio_farm_ms();
	put_age_short(age + 9, now >= ri.call_ms ? now - ri.call_ms : 0u);
	put_s(age + strlen(age), " ago");
	gfx_text_c(&f_tiny, SAFE_W / 2, 212, age, C_DIM, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 232, "Home 1-key: press 0", C_DIM, C_CARD);
	draw_softkeys(ri.playing ? "Stop" : "Play", "Back");
}

// ---- 1.8-homestead14 Feature 2: Battery Load-Sag Diagnostics & Auto-Stepdown ----
static void draw_battery(void)
{
	const farm_batt_t *bt = farm_batt_state();
	draw_header_box("Battery Diag", "TX load-sag & cold stepdown");

	color_t sc = !bt->valid ? C_DIM : bt->status == FARM_BATT_WEAK ? C_RED : bt->status == FARM_BATT_COLD ? C_ORANGE : C_GREEN;
	gfx_fill(8, 70, SAFE_W - 16, 54, C_CARD);
	gfx_text(&f_tiny, 16, 76, "Pack Health:", C_DIM, C_CARD);
	gfx_text(&f_big, 16, 92, bt->valid ? farm_batt_status_label(bt->status) : "UNTESTED", sc, C_CARD);
	char pct[16], *pp = put_u(pct, rv.battery, 1, ' '); put_s(pp, "%");
	gfx_text_r(&f_med, SAFE_W - 16, 86, pct, C_WHITE, C_CARD);

	gfx_fill(8, 128, SAFE_W - 16, 94, C_CARD);
	char ln[40], *p;
	uint16_t idle = bt->v_idle_mv ? bt->v_idle_mv : rv.battery_mv;
	p = put_s(ln, "Idle:  "); p = put_u(p, idle, 1, ' '); put_s(p, " mV");
	gfx_text(&f_small, 16, 134, ln, C_TEXT, C_CARD);

	p = put_s(ln, "TX Ld: ");
	if (bt->v_load_mv) { p = put_u(p, bt->v_load_mv, 1, ' '); put_s(p, " mV"); } else put_s(p, "-- (key PTT)");
	gfx_text(&f_small, 16, 156, ln, bt->v_load_mv && bt->v_load_mv < FARM_BATT_SAG_FLOOR_MV ? C_RED : C_TEXT, C_CARD);

	p = put_s(ln, "Sag dV: "); p = put_u(p, bt->delta_mv, 1, ' ');
	p = put_s(p, "mV (max "); p = put_u(p, bt->worst_delta_mv, 1, ' '); put_s(p, ")");
	gfx_text(&f_tiny, 16, 180, ln, C_CYAN, C_CARD);

	p = put_s(ln, "Auto-Stepdowns: "); put_u(p, bt->stepdowns, 1, ' ');
	gfx_text(&f_tiny, 16, 200, ln, C_DIM, C_CARD);

	// Toggle row
	gfx_fill(8, 228, SAFE_W - 16, 32, FV_SEL);
	gfx_text(&f_small, 16, 236, "Auto-Stepdown", C_WHITE, FV_SEL);
	gfx_text_r(&f_small, SAFE_W - 16, 236, bt->auto_stepdown ? "ON" : "OFF", bt->auto_stepdown ? C_GREEN : C_ORANGE, FV_SEL);
	draw_softkeys("Toggle", "Back");
}

// ---- 1.8-homestead14 Feature 3: Strict Fleet Allowlist & Spoof/Replay Guard ----
static void draw_guard(void)
{
	const farm_guard_t *gd = farm_guard_state();
	draw_header_box("Fleet Guard", "AES-256 allowlist & IV replay");

	gfx_fill(8, 72, SAFE_W - 16, 34, FV_SEL);
	gfx_text(&f_small, 16, 81, "Strict Fleet Guard", C_WHITE, FV_SEL);
	gfx_text_r(&f_small, SAFE_W - 16, 81, gd->enabled ? "ON" : "OFF", gd->enabled ? C_GREEN : C_ORANGE, FV_SEL);

	gfx_fill(8, 112, SAFE_W - 16, 78, C_CARD);
	gfx_text(&f_tiny, 14, 118, "Allowed Fleet (5 Radios):", C_CYAN, C_CARD);
	{
		int pc = farm_fleet_private_count();
		if (pc > 0) {
			int shown = 0, cn = contacts_count();
			for (int i = 0; i < cn && shown < 2; i++) {
				contact_t c;
				if (!contacts_get(i, &c) || !c.priv || !c.id) continue;
				char ln2[40], *q = ln2;
				if (c.name[0]) { q = put_s(q, c.name); q = put_s(q, "  "); }
				put_u(q, c.id, 1, ' ');
				gfx_text(&f_tiny, 14, 136 + shown * 15, ln2, C_TEXT, C_CARD);
				shown++;
			}
			if (pc > shown) {
				char more[32], *m = put_s(more, "+"); m = put_u(m, (uint32_t)(pc - shown), 1, ' '); put_s(m, " more contacts");
				gfx_text(&f_tiny, 14, 168, more, C_DIM, C_CARD);
			} else {
				gfx_text(&f_tiny, 14, 168, "(Drops all other IDs)", C_DIM, C_CARD);
			}
		} else {
			gfx_text(&f_tiny, 14, 136, "No Private Call contacts", C_TEXT, C_CARD);
			gfx_text(&f_tiny, 14, 152, "Fallback: AES-256 auth only", C_DIM, C_CARD);
			gfx_text(&f_tiny, 14, 168, "Add team as Private contacts", C_DIM, C_CARD);
		}
	}

	gfx_fill(8, 196, SAFE_W - 16, 66, C_CARD);
	char ln[40], *p = put_s(ln, "UNAUTH: "); p = put_u(p, gd->unauth_cnt, 1, ' ');
	p = put_s(p, "  REPLAY: "); put_u(p, gd->replay_cnt, 1, ' ');
	gfx_text(&f_small, 14, 204, ln, (gd->unauth_cnt || gd->replay_cnt) ? C_RED : C_GREEN, C_CARD);
	if (gd->last_kind) {
		char ls[40], *q = put_s(ls, gd->last_kind == 1 ? "Last: UNAUTH ID " : "Last: REPLAY ID ");
		put_u(q, gd->last_src, 1, ' ');
		gfx_text(&f_tiny, 14, 230, ls, C_ORANGE, C_CARD);
	} else {
		gfx_text(&f_tiny, 14, 230, "No spoof/replay events", C_DIM, C_CARD);
	}
	gfx_text(&f_tiny, 14, 246, "# = Reset counters", C_DIM, C_CARD);
	draw_softkeys("Toggle", "Back");
}

// ---- 1.8-homestead14 Feature 4: Silent RF Jamming / RFI Watch + Cross-Band Hop ----
static void draw_rfi(void)
{
	const farm_rfi_t *rf2 = farm_rfi_state();
	draw_header_box("RFI Watch", "OK:On/Off Up/Dn:Thr #:Move");

	gfx_fill(8, 72, SAFE_W - 16, 134, C_CARD);
	if (rf2->alert_active) {
		gfx_text_c(&f_big, SAFE_W / 2, 82, "RF JAM / RFI!", C_RED, C_CARD);
	} else {
		gfx_text_c(&f_big, SAFE_W / 2, 82, rf2->enabled ? "CLEAR" : "WATCH OFF", rf2->enabled ? C_GREEN : C_DIM, C_CARD);
	}

	char nf[32], ds[10];
	put_signed(ds, rf2->cur_dbm);
	char *p = put_s(nf, "Noise Floor: "); p = put_s(p, ds); put_s(p, " dBm");
	gfx_text_c(&f_small, SAFE_W / 2, 122, nf, rf2->cur_dbm > rf2->thresh_dbm ? C_RED : C_CYAN, C_CARD);

	// Continuous interference bar (0..8s)
	int bw = SAFE_W - 44;
	gfx_fill(22, 150, bw, 14, C_BG);
	uint32_t hm = rf2->high_ms > FARM_RFI_HOLD_MS ? FARM_RFI_HOLD_MS : rf2->high_ms;
	int fill = (int)(hm * (uint32_t)bw / FARM_RFI_HOLD_MS);
	if (fill > 0) gfx_fill(22, 150, fill, 14, rf2->alert_active ? C_RED : C_ORANGE);

	char tm[36], *tp = put_s(tm, "Hold: ");
	tp = put_u(tp, rf2->high_ms / 1000u, 1, ' '); *tp++ = '.'; *tp++ = (char)('0' + ((rf2->high_ms / 100u) % 10u));
	{
		char ths[8]; put_signed(ths, rf2->thresh_dbm);
		tp = put_s(tp, "s / 8.0s (>"); tp = put_s(tp, ths); put_s(tp, " dBm)");
	}
	gfx_text_c(&f_tiny, SAFE_W / 2, 174, tm, C_DIM, C_CARD);

	gfx_fill(8, 212, SAFE_W - 16, 48, FV_SEL);
	gfx_text_c(&f_small, SAFE_W / 2, 220, "Press # : Cross-Band Hop", C_WHITE, FV_SEL);
	gfx_text_c(&f_tiny, SAFE_W / 2, 240, "VHF1 -> UHF1 -> VHF2 -> UHF2", C_CYAN, FV_SEL);
	draw_softkeys("Toggle", "Back");
}

// ---- 1.8-homestead14 Feature 5: One-Tap "Come-To-Me" Live Homing Screen ----
static void draw_thick_line(int x0, int y0, int x1, int y1, int r, color_t c)
{
	int dx = x1 > x0 ? x1 - x0 : x0 - x1;
	int dy = y1 > y0 ? y1 - y0 : y0 - y1;
	int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
	int err = dx - dy;
	for (;;) {
		gfx_fill(x0 - r, y0 - r, 2 * r + 1, 2 * r + 1, c);
		if (x0 == x1 && y0 == y1) break;
		int e2 = 2 * err;
		if (e2 > -dy) { err -= dy; x0 += sx; }
		if (e2 < dx)  { err += dx; y0 += sy; }
	}
}

static void draw_compass_arrow(int cx, int cy, int deg, color_t col)
{
	// 16-point sin/cos table scaled by 100 (0=N, 90=E, 180=S, 270=W)
	static const int8_t sx[16] = { 0, 38, 71, 92, 100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38 };
	static const int8_t sy[16] = { -100, -92, -71, -38, 0, 38, 71, 92, 100, 92, 71, 38, 0, -38, -71, -92 };
	int idx = ((deg % 360 + 360) % 360 + 11) * 16 / 360;
	idx &= 15;
	int dx = sx[idx], dy = sy[idx];
	// Outer ring ticks (N/E/S/W)
	gfx_text_c(&f_tiny, cx, cy - 42, "N", C_DIM, C_CARD);
	gfx_text_c(&f_tiny, cx, cy + 32, "S", C_DIM, C_CARD);
	gfx_text(&f_tiny, cx + 38, cy - 5, "E", C_DIM, C_CARD);
	gfx_text(&f_tiny, cx - 44, cy - 5, "W", C_DIM, C_CARD);

	int tx = cx + dx * 30 / 100, ty = cy + dy * 30 / 100;
	int bx = cx - dx * 22 / 100, by = cy - dy * 22 / 100;
	// Arrow shaft
	draw_thick_line(bx, by, tx, ty, 3, col);
	// Arrowhead wings (+/- 135 deg from tip)
	int px = -dy, py = dx;	// perpendicular
	int wx1 = cx + dx * 12 / 100 + px * 16 / 100;
	int wy1 = cy + dy * 12 / 100 + py * 16 / 100;
	int wx2 = cx + dx * 12 / 100 - px * 16 / 100;
	int wy2 = cy + dy * 12 / 100 - py * 16 / 100;
	draw_thick_line(tx, ty, wx1, wy1, 3, col);
	draw_thick_line(tx, ty, wx2, wy2, 3, col);
}

static void draw_homing(void)
{
	const farm_homing_t *hm = farm_homing_state();
	tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
	if (fv_tgt_sel >= nt) fv_tgt_sel = nt ? nt - 1 : 0;

	char sub[36], nm[18];
	uint32_t tid = hm->active ? hm->target_id : (nt ? tgts[fv_tgt_sel].id : 0);
	if (FARM_IS_UV32_ID(tid)) {
		if (tid & 0xFFu) { char *np = put_s(nm, "UV-32 #"); put_u(np, tid & 0xFFu, 1, ' '); }
		else strcpy(nm, "UV-32 (FM TEXT)");
	} else if (tid) put_caller(nm, tid, 0); else strcpy(nm, "No Target");
	char *sp = put_s(sub, nm); sp = put_s(sp, "  ("); sp = put_u(sp, hm->iv_sec, 1, ' '); put_s(sp, "s ping)");
	draw_header_box("Live Homing", sub);

	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);
	if (!hm->active) {
		gfx_text_c(&f_med, SAFE_W / 2, 118, nm, C_WHITE, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 156, "Up/Dn: pick target radio", C_CYAN, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 176, "P1/P2: toggle 30s / 60s", C_DIM, C_CARD);
		gfx_text_c(&f_small, SAFE_W / 2, 208, "Press OK to Lock & Track", C_GREEN, C_CARD);
		draw_softkeys("Start", "Back");
		return;
	}

	if (!hm->has_fix) {
		gfx_text_c(&f_med, SAFE_W / 2, 130, "PINGING...", C_CYAN, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 166, FARM_IS_UV32_ID(tid) ? "Waiting for FM TEXT GPS" : "Waiting for encrypted GPS", C_DIM, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 196, "OK = Ping Now   Back = Stop", C_DIM, C_CARD);
		draw_softkeys("Ping", "Stop");
		return;
	}

	// Giant directional arrow
	draw_compass_arrow(SAFE_W / 2, 118, hm->bearing_deg, hm->arrived ? C_GREEN : C_CYAN);

	// Big glove-readable distance + cardinal
	char dstr[32];
	if (hm->arrived) {
		char *p = put_u(dstr, hm->dist_m, 1, ' '); put_s(p, "m ARRIVED!");
		gfx_text_c(&f_med, SAFE_W / 2, 174, dstr, C_GREEN, C_CARD);
	} else {
		char ms[10]; put_mi10(ms, hm->mi10);
		char *p = put_s(dstr, ms); p = put_s(p, " mi ");
		put_s(p, farm_dir16[((hm->bearing_deg + 11) * 16 / 360) & 15]);
		gfx_text_c(&f_big, SAFE_W / 2, 170, dstr, C_WHITE, C_CARD);
	}

	// Target motion + fix age
	char info[44] = "", mot[18] = "", age[12];
	if (hm->tgt_spd || hm->tgt_hdg16 < 16) farm_motion_fmt(mot, hm->tgt_spd, hm->tgt_hdg16);
	uint32_t now = radio_farm_ms();
	put_age_short(age, now >= hm->last_fix_ms ? now - hm->last_fix_ms : 0u);
	char *ip = info;
	if (mot[0]) { ip = put_s(ip, mot); ip = put_s(ip, "  "); }
	ip = put_s(ip, age); put_s(ip, " ago");
	gfx_text_c(&f_tiny, SAFE_W / 2, 214, info, C_CYAN, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 236, "OK:Ping  P1/P2:30/60s", C_DIM, C_CARD);
	draw_softkeys("Ping", "Stop");
}

void farm_ui_open_homing(uint32_t dst)
{
	if (!dst) return;
	ui_enter_app_view(A_FARM);
	farm_homing_start(dst, radio_farm_ms());
	fv_mode = FV_HOMING;
	farm_draw();
}

void farm_ui_toggle_replay(void)
{
	if (farm_replay_playing()) {
		farm_replay_abort();
		voice_stop();
		ui_toast("Replay stopped");
		return;
	}
	if (!farm_replay_start()) {
		ui_toast("No call to replay");
		return;
	}
	ui_toast("Replaying last call...");
}


// ---- 1.8-homestead17 Views: Fleet Move, Speed Watch, Range HOT/COLD, EMCON, Rotation, DF Fix, Duress PIN ----
static void draw_move(void)
{
	const farm_move_t *mv = farm_move_state();
	draw_header_box("Fleet Move", "Up/Dn:Ch  OK:Send WXQ");
	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);
	for (int i = 0; i < FARM_CH_N; i++) {
		int y = 76 + i * 24;
		int sel = (i == fv_move_sel);
		color_t bg = sel ? FV_SEL : C_CARD;
		gfx_fill(14, y, SAFE_W - 28, 22, bg);
		char l[28], *p = put_s(l, farm_ch_name[i]);
		p = put_s(p, "  ");
		p = put_u(p, farm_ch_hz[i] / 1000000u, 1, ' '); *p++ = '.';
		p = put_u(p, (farm_ch_hz[i] % 1000000u) / 1000u, 3, '0');
		*p = 0;
		gfx_text(&f_small, 20, y + 3, l, sel ? C_WHITE : C_TEXT, bg);
		if (radio_farm_cur_ch_idx() == i) gfx_text(&f_tiny, SAFE_W - 58, y + 5, "HERE", C_CYAN, bg);
	}
	if (mv->active || mv->done) {
		char hdr[36], *hp = put_s(hdr, mv->active ? "Moving -> " : "Moved -> ");
		hp = put_s(hp, farm_ch_name[mv->target_idx & 3u]);
		if (mv->active) {
			uint32_t rem = FARM_MOVE_SWITCH_MS > mv->elapsed_ms ? (FARM_MOVE_SWITCH_MS - mv->elapsed_ms + 999u) / 1000u : 0u;
			hp = put_s(hp, " ("); hp = put_u(hp, rem, 1, ' '); put_s(hp, "s)");
		}
		gfx_text(&f_tiny, 16, 176, hdr, C_YELLOW, C_CARD);
		for (int i = 0; i < FARM_FLEET_N; i++) {
			int col = (i < 3) ? 16 : 114;
			int row = (i < 3) ? i : (i - 3);
			int y = 196 + row * 19;
			char s[20], *sp = put_s(s, "R"); *sp++ = (char)('1' + i);
			int is_me = (farm_fleet_slot_id(i) == radio_dmr_id_now());
			int acked = (mv->ack_mask & (1u << i)) != 0;
			put_s(sp, is_me ? ":ME" : acked ? ":ACK" : ":no ack");
			gfx_text(&f_tiny, col, y, s, is_me ? C_CYAN : acked ? C_GREEN : C_DIM, C_CARD);
		}
	} else {
		gfx_text_c(&f_tiny, SAFE_W / 2, 198, "Sends 3x AES WXQ, waits 5s", C_DIM, C_CARD);
		gfx_text_c(&f_tiny, SAFE_W / 2, 218, "then switches this radio.", C_DIM, C_CARD);
	}
	draw_softkeys("Send", "Back");
}

static void draw_speed(void)
{
	const farm_speed_t *sp = farm_speed_state();
	draw_header_box("Speed Watch", "Up/Dn:Row  OK:Change");
	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);
	char l0[28], l1[28], l2[36], l3[36];
	if (sp->limit_mph) { char *p = put_s(l0, "Limit: "); p = put_u(p, sp->limit_mph, 1, ' '); put_s(p, " mph"); }
	else strcpy(l0, "Limit: Off");
	{ char nm[18]; put_caller(nm, sp->parent_id, 0); char *p = put_s(l1, "Parent: "); put_s(p, nm); }
	{ char *p = put_s(l2, "Now: "); p = put_u(p, sp->cur_mph, 1, ' '); p = put_s(p, " mph  Max: ");
	  if (sp->max_valid) { p = put_u(p, sp->max_mph, 1, ' '); put_s(p, " mph"); } else put_s(p, "--"); }
	if (sp->max_valid) {
		char *p = put_s(l3, "Max @ "); p = put_u(p, sp->max_h, 2, '0'); *p++ = ':'; p = put_u(p, sp->max_m, 2, '0');
		put_s(p, " UTC");
	} else strcpy(l3, "No GPS speed logged yet");

	const char *rows[3] = { l0, l1, "Reset Session Max" };
	for (int i = 0; i < 3; i++) {
		int y = 78 + i * 32;
		int sel = (i == fv_spd_row);
		color_t bg = sel ? FV_SEL : C_CARD;
		gfx_fill(14, y, SAFE_W - 28, 28, bg);
		gfx_text(&f_small, 20, y + 6, rows[i], sel ? C_WHITE : C_TEXT, bg);
	}
	gfx_text(&f_small, 16, 184, l2, C_CYAN, C_CARD);
	gfx_text(&f_tiny, 16, 208, l3, C_DIM, C_CARD);
	if (sp->max_valid) {
		char loc[12]; geo_locator(sp->max_lat_e5, sp->max_lon_e5, 6, loc);
		char g[28], *gp = put_s(g, "Grid: "); put_s(gp, loc);
		gfx_text(&f_tiny, 16, 226, g, C_DIM, C_CARD);
	}
	draw_softkeys("Change", "Back");
}

static void draw_range(void)
{
	const farm_range_t *rg = farm_range_state();
	draw_header_box("Range HOT/COLD", rg->hot ? "LIVE FIRE ACTIVE!" : "OK:Change  #:Aim WP");
	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);
	char r0[28], r1[32], r2[28], r3[28];
	strcpy(r0, rg->hot ? "State: HOT (OK->COLD)" : "State: COLD (OK->HOT)");
	if (fv_rng_typing) {
		char *p = put_s(r1, "Bearing: "); p = put_u(p, fv_rng_deg_buf, 1, ' '); put_s(p, "_ deg");
	} else {
		char *p = put_s(r1, "Bearing: "); p = put_u(p, rg->fan_bearing, 3, '0'); put_s(p, " deg");
	}
	{ char *p = put_s(r2, "Range: "); put_s(p, farm_range_dist_lbl[rg->fan_dist_idx & 3u]); }
	{ char *p = put_s(r3, "Fan: +/-"); p = put_u(p, rg->fan_half_deg, 1, ' '); put_s(p, " deg"); }

	const char *rows[4] = { r0, r1, r2, r3 };
	for (int i = 0; i < 4; i++) {
		int y = 74 + i * 26;
		int sel = (i == fv_rng_row);
		color_t bg = (i == 0 && rg->hot) ? C_RED : sel ? FV_SEL : C_CARD;
		gfx_fill(14, y, SAFE_W - 28, 24, bg);
		gfx_text(&f_small, 18, y + 4, rows[i], (sel || (i == 0 && rg->hot)) ? C_WHITE : C_TEXT, bg);
	}
	if (rg->hot && rg->is_shooter) {
		gfx_text(&f_tiny, 16, 182, "ACKs (Radio 1-5):", C_YELLOW, C_CARD);
		for (int i = 0; i < FARM_FLEET_N; i++) {
			int col = (i < 3) ? 16 : 114;
			int row = (i < 3) ? i : (i - 3);
			int y = 198 + row * 18;
			char s[18], *sp = put_s(s, "R"); *sp++ = (char)('1' + i);
			int is_me = (farm_fleet_slot_id(i) == radio_dmr_id_now());
			int acked = (rg->ack_mask & (1u << i)) != 0;
			put_s(sp, is_me ? ":SHTR" : acked ? ":ACK" : ":wait");
			gfx_text(&f_tiny, col, y, s, is_me ? C_CYAN : acked ? C_GREEN : C_DIM, C_CARD);
		}
	} else if (rg->hot) {
		char s[36], nm[16]; put_caller(nm, rg->shooter_id, 0);
		char *p = put_s(s, "Shooter: "); put_s(p, nm);
		gfx_text(&f_small, 16, 186, s, C_RED, C_CARD);
		gfx_text(&f_tiny, 16, 210, rg->in_fan ? "WARNING: IN FIRING FAN!" : (rg->acked_local ? "ACK sent" : "Press OK to ACK"), rg->in_fan ? C_RED : C_GREEN, C_CARD);
	} else {
		gfx_text(&f_tiny, 16, 190, "Row 2: OK=GPS hdg, 0-9=type", C_DIM, C_CARD);
		gfx_text(&f_tiny, 16, 210, "       # = aim at WP 1..6", C_DIM, C_CARD);
	}
	draw_softkeys("Apply", "Back");
}

static void draw_emcon(void)
{
	int on = farm_emcon_is_on();
	draw_header_box("EMCON (Go Dark)", "Session-only (resets on boot)");
	gfx_fill(8, 72, SAFE_W - 16, 188, C_CARD);
	gfx_text_c(&f_big, SAFE_W / 2, 92, on ? "EMCON ACTIVE" : "EMCON OFF", on ? C_RED : C_GREEN, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 134, "Suppresses ALL auto-TX, ACKs,", C_TEXT, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 152, "beacons, roger/TPT, LEDs, beeps.", C_TEXT, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 176, "Manual PTT & Distress still work.", C_CYAN, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 200, "Screen wakes 5s on keypress.", C_DIM, C_CARD);
	draw_softkeys(on ? "Turn Off" : "Go Dark", "Back");
}

static void draw_rot(void)
{
	const farm_rot_t *rt = farm_rot_state();
	draw_header_box("Ch Rotation", "GPS-UTC AES-256 Hop");
	gfx_fill(8, 72, SAFE_W - 16, 188, C_CARD);
	char pstr[24];
	if (rt->period_min) { char *p = put_s(pstr, "Every "); p = put_u(p, rt->period_min, 1, ' '); put_s(p, " min"); }
	else strcpy(pstr, "OFF");
	gfx_text_c(&f_big, SAFE_W / 2, 92, pstr, rt->period_min ? C_YELLOW : C_DIM, C_CARD);
	if (rt->period_min) {
		if (!rt->have_time) {
			gfx_text_c(&f_small, SAFE_W / 2, 138, "ROT: no time (need GPS UTC)", C_ORANGE, C_CARD);
		} else {
			char cd[32], *p = put_s(cd, "Next hop: ");
			p = put_u(p, rt->rem_s / 60u, 1, '0'); *p++ = ':'; p = put_u(p, rt->rem_s % 60u, 2, '0');
			p = put_s(p, " -> "); put_s(p, farm_ch_name[rt->target_idx & 3u]);
			gfx_text_c(&f_small, SAFE_W / 2, 138, cd, C_CYAN, C_CARD);
		}
		gfx_text_c(&f_tiny, SAFE_W / 2, 172, rt->on_farm_ch ? "Active on farm channel" : "Tune VH1/VH2/UH1/UH2 to run", C_DIM, C_CARD);
	}
	gfx_text_c(&f_tiny, SAFE_W / 2, 200, "Defers mid-call. Fleet Move turns", C_DIM, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 218, "rotation OFF automatically.", C_DIM, C_CARD);
	draw_softkeys("Cycle", "Back");
}

static void draw_df(void)
{
	draw_header_box("DF Fix (3-Brg)", "OK:Add *:Null #:SaveWP 0:Pk");
	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);
	int cur = farm_df_cur_rssi(), pk = farm_df_peak_rssi();
	char rl[36], s1[8], s2[8];
	put_signed(s1, cur); put_signed(s2, pk);
	char *p = put_s(rl, "RSSI "); p = put_s(p, s1); p = put_s(p, "  Pk "); p = put_s(p, s2); put_s(p, " dBm");
	gfx_text(&f_small, 14, 75, rl, C_CYAN, C_CARD);
	int bw = SAFE_W - 32;
	gfx_fill(16, 96, bw, 10, C_BG);
	int cl = cur < -130 ? -130 : cur > -50 ? -50 : cur;
	int fw = (cl + 130) * bw / 80;
	if (fw > 0) gfx_fill(16, 96, fw, 10, fw > bw * 2 / 3 ? C_RED : C_GREEN);

	char nl[38];
	if (fv_df_typing) {
		char *q = put_s(nl, "Type brg: "); q = put_u(q, fv_df_deg_buf, 1, ' '); put_s(q, "_ (OK=save)");
	} else {
		strcpy(nl, farm_df_null_mode() ? "Null(+180): ON  (body away)" : "Null(+180): OFF (*=toggle)");
	}
	gfx_text(&f_tiny, 14, 110, nl, farm_df_null_mode() ? C_YELLOW : C_DIM, C_CARD);

	int cnt = farm_df_count();
	for (int i = 0; i < cnt; i++) {
		const farm_df_obs_t *o = farm_df_obs(i);
		char ob[32], *q = put_s(ob, "#"); *q++ = (char)('1' + i);
		q = put_s(q, ": "); q = put_u(q, o->bearing_deg, 3, '0'); q = put_s(q, " deg");
		gfx_text(&f_tiny, 14 + (i % 2) * 98, 128 + (i / 2) * 16, ob, C_TEXT, C_CARD);
	}
	if (cnt >= 2) {
		farm_df_obs_t arr[FARM_DF_MAX];
		for (int i = 0; i < cnt; i++) arr[i] = *farm_df_obs(i);
		farm_df_res_t res;
		if (farm_df_solve(arr, cnt, &res)) {
			char fx[38] = "Fix: ";
			if (gps.fix) {
				uint32_t dm = geo_metres_e5(gps.lat_e5, gps.lon_e5, res.lat_e5, res.lon_e5);
				int br = geo_bearing_e5(gps.lat_e5, gps.lon_e5, res.lat_e5, res.lon_e5);
				char ms_s[10]; put_mi10(ms_s, (uint16_t)((dm * 10u + 804u) / 1609u));
				char *q = put_s(fx, "Fix "); q = put_s(q, ms_s); q = put_s(q, "mi ");
				q = put_u(q, (uint32_t)br, 3, '0'); put_s(q, "d");
			} else {
				char loc[10]; geo_locator(res.lat_e5, res.lon_e5, 6, loc);
				put_s(fx + 5, loc);
			}
			gfx_text(&f_small, 14, 168, fx, C_GREEN, C_CARD);
			char ql[38], *q = put_s(ql, "RMS "); q = put_u(q, res.rms_m, 1, ' ');
			q = put_s(q, "m  Ang "); q = put_u(q, res.min_angle_deg, 1, ' '); *q++ = 'd'; *q = 0;
			gfx_text(&f_tiny, 14, 190, ql, res.shallow_warn ? C_ORANGE : C_CYAN, C_CARD);
			if (res.shallow_warn) gfx_text(&f_tiny, 14, 208, "WARN: Shallow angle <20d!", C_ORANGE, C_CARD);
			else if (res.behind_warn) gfx_text(&f_tiny, 14, 208, "WARN: Fix behind ray!", C_ORANGE, C_CARD);
			else gfx_text(&f_tiny, 14, 208, "Press # to Save as Waypoint", C_GREEN, C_CARD);
		} else {
			gfx_text(&f_small, 14, 174, "Parallel rays - move site", C_ORANGE, C_CARD);
		}
	} else {
		gfx_text(&f_tiny, 14, 172, "OK: record GPS heading", C_DIM, C_CARD);
		gfx_text(&f_tiny, 14, 190, "1-9: type deg  P2: clear", C_DIM, C_CARD);
		gfx_text(&f_tiny, 14, 208, "Null = body away -> +180d", C_DIM, C_CARD);
	}
	draw_softkeys("Record", "Back");
}

static void draw_duress_pin(void)
{
	draw_header_box("Duress PIN", "Covert unlock distress");
	gfx_fill(8, 72, SAFE_W - 16, 188, C_CARD);
	gfx_text_c(&f_small, SAFE_W / 2, 92, farm_duress_pin_is_set() ? "Duress PIN: SET" : "Duress PIN: OFF", farm_duress_pin_is_set() ? C_ORANGE : C_DIM, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 122, "Type 4 digits to set, # to clear", C_CYAN, C_CARD);
	for (int i = 0; i < 4; i++) gfx_round(56 + i * 30, 152, 18, 18, 9, i < fv_dpin_cnt ? C_TEXT : C_SEP, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 192, "Unlocks normally, sends silent", C_DIM, C_CARD);
	gfx_text_c(&f_tiny, SAFE_W / 2, 210, "WXD duress every 30s.", C_DIM, C_CARD);
	draw_softkeys("Clear(#)", "Back");
}

static void farm_draw_raw(void);
static void farm_draw_full(int full) { (void)full; farm_draw_raw(); }
static uint32_t fv_live_sig;
static uint32_t fv_dry_sig(void)		// 1.8-homestead17b: what the screen would show, as a number (nothing drawn)
{
	gfx_dry = 1; gfx_sig = 2166136261u;
	ui_repaint_app(farm_draw_full);
	gfx_dry = 0;
	return gfx_sig;
}
void farm_draw(void)
{
	farm_draw_raw();
	fv_live_sig = fv_dry_sig();
}
static void fv_live_redraw(void)		// a live screen drawn again only when something on it changed, over itself (no clear)
{
	uint32_t s = fv_dry_sig();
	if (s == fv_live_sig) return;
	fv_live_sig = s;
	ui_repaint_app(farm_draw_full);
}
static void farm_draw_raw(void)
{
	switch (fv_mode) {
	case FV_MENU:        draw_menu(); break;
	case FV_LINK:        draw_link(); break;
	case FV_GEOFENCE:    draw_geofence(); break;
	case FV_BREADCRUMBS: draw_breadcrumbs(); break;
	case FV_DISTRESS:    draw_distress(); break;
	case FV_WAYPOINTS:   draw_waypoints(); break;
	case FV_WP_GUIDE:    draw_wp_guide(); break;
	case FV_WP_SEND:     draw_target_pick("Send Pin", farm_wp_names[fv_wp_sel], "Send"); break;
	case FV_DAYLIGHT:    draw_daylight(); break;
	case FV_ECHO:        draw_echo(); break;
	case FV_NIGHT:       draw_night(); break;
	case FV_ACTIVITY:    draw_activity(); break;
	case FV_WATCH:       draw_watch(); break;
	case FV_COV:         draw_cov(); break;
	case FV_FIND_PICK:   draw_target_pick("Find Radio", "Pick missing farm radio", "Beacon"); break;
	case FV_FIND_LIVE:   draw_find_live(); break;
	case FV_STAT_PICK:   draw_target_pick("Status Ping", "Pick target farm radio", "Next"); break;
	case FV_STAT_SEND:   draw_stat_send(); break;
	case FV_REPLAY:      draw_replay(); break;
	case FV_BATTERY:     draw_battery(); break;
	case FV_GUARD:       draw_guard(); break;
	case FV_RFI:         draw_rfi(); break;
	case FV_HOMING:      draw_homing(); break;
	case FV_MOVE:        draw_move(); break;
	case FV_SPEED:       draw_speed(); break;
	case FV_RANGE:       draw_range(); break;
	case FV_EMCON:       draw_emcon(); break;
	case FV_ROT:         draw_rot(); break;
	case FV_DF:          draw_df(); break;
	case FV_DURESS_PIN:  draw_duress_pin(); break;
	}
}

void farm_key(int k)
{
	if (fv_mode == FV_MENU) {
		if (k == K_BACK) { ui_leave_app(); return; }
		if (k == K_UP)   { fv_sel = (fv_sel + FV_MENU_N - 1) % FV_MENU_N; farm_draw(); return; }
		if (k == K_DOWN) { fv_sel = (fv_sel + 1) % FV_MENU_N; farm_draw(); return; }
		if (k == K_OK) {
			static const uint8_t map[FV_MENU_N] = {
				FV_REPLAY, FV_BATTERY, FV_GUARD, FV_RFI, FV_HOMING,
				FV_LINK, FV_GEOFENCE, FV_BREADCRUMBS, FV_DISTRESS,
				FV_WAYPOINTS, FV_DAYLIGHT, FV_ECHO, FV_NIGHT,
				FV_ACTIVITY, FV_WATCH, FV_COV, FV_FIND_PICK, FV_STAT_PICK,
				FV_MOVE, FV_SPEED, FV_RANGE, FV_EMCON, FV_ROT, FV_DF, FV_DURESS_PIN
			};
			fv_mode = map[fv_sel];
			fv_distress_hold_ms = 0;
			if (fv_mode == FV_LINK) {
				uint32_t anc = farm_link_anchor_get();
				tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
				fv_tgt_sel = 0;
				for (int i = 0; i < nt; i++) if (tgts[i].id == anc) { fv_tgt_sel = i; break; }
			}
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_LINK) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
		if (k == K_UP && nt)   { fv_tgt_sel = (fv_tgt_sel + nt - 1) % nt; farm_draw(); return; }
		if (k == K_DOWN && nt) { fv_tgt_sel = (fv_tgt_sel + 1) % nt; farm_draw(); return; }
		if ((k == K_OK || k == K_1) && nt) {
			farm_link_anchor_set(tgts[fv_tgt_sel].id);
			if (!radio_send_link_check(tgts[fv_tgt_sel].id)) ui_toast(radio_tx_why());
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_GEOFENCE) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_UP)   { fv_gf_row = (fv_gf_row + 3) % 4; farm_draw(); return; }
		if (k == K_DOWN) { fv_gf_row = (fv_gf_row + 1) % 4; farm_draw(); return; }
		if (k == K_STAR) {
			if (!gps.fix) { ui_toast("No GPS fix"); return; }
			farm_gf_set_here(gps.lat_e5, gps.lon_e5);
			ui_toast("Geofence center saved");
			farm_draw();
			return;
		}
		if (k == K_OK || k == K_P1 || k == K_P2) {
			farm_gf_cfg_t c = *farm_gf_cfg();
			int dir = (k == K_P1) ? -1 : 1;
			if (fv_gf_row == 0) c.enabled = !c.enabled;
			else if (fv_gf_row == 1) c.mode = (uint8_t)((c.mode + 8 + dir) % (2 + FARM_WP_N));
			else if (fv_gf_row == 2) c.radius_idx = (uint8_t)((c.radius_idx + FARM_GF_RADII_N + dir) % FARM_GF_RADII_N);
			else c.trigger = (uint8_t)((c.trigger + 3 + dir) % 3);
			farm_gf_set(&c);
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_BREADCRUMBS) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		int n = farm_bc_count_ids();
		if (n && (k == K_UP || k == K_P1)) { fv_bc_sel = (fv_bc_sel + n - 1) % n; farm_draw(); return; }
		if (n && (k == K_DOWN || k == K_P2 || k == K_OK)) { fv_bc_sel = (fv_bc_sel + 1) % n; farm_draw(); return; }
		return;
	}

	if (fv_mode == FV_DISTRESS) {
		if (k == K_BACK && !farm_distress_tx_active()) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK && farm_distress_tx_active()) {
			if (!radio_send_distress(0)) ui_toast(radio_tx_why());
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_WAYPOINTS) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_UP)   { fv_wp_sel = (fv_wp_sel + FARM_WP_N - 1) % FARM_WP_N; farm_draw(); return; }
		if (k == K_DOWN) { fv_wp_sel = (fv_wp_sel + 1) % FARM_WP_N; farm_draw(); return; }
		if (k == K_STAR) {
			if (!gps.fix) { ui_toast("No GPS fix"); return; }
			farm_wp_set(fv_wp_sel, gps.lat_e5, gps.lon_e5);
			char t[32], *p = put_s(t, "Saved "); put_s(p, farm_wp_names[fv_wp_sel]);
			ui_toast(t);
			farm_draw();
			return;
		}
		if (k == K_HASH) {
			farm_wp_clear(fv_wp_sel);
			ui_toast("Waypoint cleared");
			farm_draw();
			return;
		}
		if (k == K_2) {
			if (!farm_wp_get(fv_wp_sel)->valid) { ui_toast("Slot is empty"); return; }
			fv_tgt_sel = 0; fv_mode = FV_WP_SEND; farm_draw(); return;
		}
		if (k == K_OK) {
			if (!farm_wp_get(fv_wp_sel)->valid) {
				if (!gps.fix) { ui_toast("Empty (no GPS fix)"); return; }
				farm_wp_set(fv_wp_sel, gps.lat_e5, gps.lon_e5);
				char t[32], *p = put_s(t, "Saved "); put_s(p, farm_wp_names[fv_wp_sel]);
				ui_toast(t);
				farm_draw();
				return;
			}
			fv_mode = FV_WP_GUIDE; farm_draw();
		}
		return;
	}

	if (fv_mode == FV_WP_GUIDE) {
		if (k == K_BACK) { fv_mode = FV_WAYPOINTS; farm_draw(); return; }
		if (k == K_OK || k == K_2) { fv_tgt_sel = 0; fv_mode = FV_WP_SEND; farm_draw(); return; }
		return;
	}

	if (fv_mode == FV_WP_SEND) {
		if (k == K_BACK) { fv_mode = FV_WAYPOINTS; farm_draw(); return; }
		tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
		if (k == K_UP && nt)   { fv_tgt_sel = (fv_tgt_sel + nt - 1) % nt; farm_draw(); return; }
		if (k == K_DOWN && nt) { fv_tgt_sel = (fv_tgt_sel + 1) % nt; farm_draw(); return; }
		if (k == K_OK && nt) {
			const farm_wp_t *w = farm_wp_get(fv_wp_sel);
			if (w && w->valid) {
				if (!radio_send_waypoint(tgts[fv_tgt_sel].id, (uint8_t)fv_wp_sel, w->lat_e5, w->lon_e5))
					ui_toast(radio_tx_why());
				else
					ui_toast("Sending pin...");
			}
			fv_mode = FV_WAYPOINTS;
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_DAYLIGHT) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); }
		return;
	}

	if (fv_mode == FV_ECHO) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) {
			farm_echo_set(!farm_echo_is_on());
			ui_toast(farm_echo_is_on() ? "Echo Test ARMED" : "Echo Test off");
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_NIGHT) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK || k == K_UP || k == K_DOWN) {
			int cur = farm_night_get_mode();
			int nxt = (k == K_UP) ? (cur + 2) % 3 : (cur + 1) % 3;
			farm_night_set_mode(nxt);
			apply_night_backlight(farm_night_is_active());
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_ACTIVITY) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		int n = farm_act_count();
		if (k == K_STAR) { farm_act_clear(); fv_act_sel = fv_act_top = 0; ui_toast("Activity log cleared"); farm_draw(); return; }
		if (k == K_UP && n)   { fv_act_sel = (fv_act_sel + n - 1) % n; farm_draw(); return; }
		if (k == K_DOWN && n) { fv_act_sel = (fv_act_sel + 1) % n; farm_draw(); return; }
		if (k == K_OK && n) {
			const farm_act_t *a = farm_act_get(fv_act_sel);
			if (a) farm_ui_send_status(a->id, FARM_STAT_COPY);
		}
		return;
	}

	if (fv_mode == FV_WATCH) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
		if (k == K_UP && nt)   { fv_tgt_sel = (fv_tgt_sel + nt - 1) % nt; farm_draw(); return; }
		if (k == K_DOWN && nt) { fv_tgt_sel = (fv_tgt_sel + 1) % nt; farm_draw(); return; }
		if (k == K_P1) { fv_iv_idx = (uint8_t)((fv_iv_idx + 3) % 4); farm_draw(); return; }
		if (k == K_P2) { fv_iv_idx = (uint8_t)((fv_iv_idx + 1) % 4); farm_draw(); return; }
		if (k >= K_0 && k <= K_3) { fv_iv_idx = (uint8_t)(k - K_0); farm_draw(); return; }
		if (k == K_OK) {
			if (fv_iv_idx == 0 || !nt) {
				farm_watch_set(0, 0);
				ui_toast("Check-In Watch off");
			} else {				farm_watch_set(tgts[fv_tgt_sel].id, iv_ms[fv_iv_idx]);
				char w[48], *p = put_s(w, "Watch: ");
				p = put_s(p, tgts[fv_tgt_sel].name); p = put_s(p, " "); put_s(p, iv_lbl[fv_iv_idx]);
				ui_toast(w);
			}
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_COV) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_STAR) {
			if (!fv_cov_clr_arm) { fv_cov_clr_arm = 1; fv_cov_clr_ms = 0; ui_toast("Press * again to clear"); return; }
			fv_cov_clr_arm = 0;
			farm_cov_clear();
			ui_toast("Coverage log cleared");
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_FIND_PICK) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
		if (k == K_UP && nt)   { fv_tgt_sel = (fv_tgt_sel + nt - 1) % nt; farm_draw(); return; }
		if (k == K_DOWN && nt) { fv_tgt_sel = (fv_tgt_sel + 1) % nt; farm_draw(); return; }
		if (k == K_OK && nt) {
			uint32_t tid = tgts[fv_tgt_sel].id;
			if (!radio_send_find_beacon(tid, 1)) { ui_toast(radio_tx_why()); return; }
			farm_find_start(tid, radio_farm_ms());
			fv_find_mute = 0;
			fv_mode = FV_FIND_LIVE;
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_FIND_LIVE) {
		if (k == K_0) { fv_find_mute = !fv_find_mute; farm_draw(); return; }
		if (k == K_BACK) {
			if (farm_find_active()) {
				radio_send_find_beacon(farm_find_target(), 2);
				farm_find_stop();
			}
			fv_mode = FV_MENU;
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_STAT_PICK) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
		if (k == K_UP && nt)   { fv_tgt_sel = (fv_tgt_sel + nt - 1) % nt; farm_draw(); return; }
		if (k == K_DOWN && nt) { fv_tgt_sel = (fv_tgt_sel + 1) % nt; farm_draw(); return; }
		if (k == K_OK && nt) { fv_pick_id = tgts[fv_tgt_sel].id; fv_mode = FV_STAT_SEND; farm_draw(); }
		return;
	}

	if (fv_mode == FV_STAT_SEND) {
		if (k == K_BACK) { fv_mode = FV_STAT_PICK; farm_draw(); return; }
		if (k == K_1 || k == K_2 || k == K_3) {
			farm_ui_send_status(fv_pick_id, (uint8_t)(k - K_0));
			fv_mode = FV_MENU;
			farm_draw();
		}
	}
	if (fv_mode == FV_REPLAY) {
		if (k == K_BACK) {
			if (farm_replay_playing()) { farm_replay_abort(); voice_stop(); }
			fv_mode = FV_MENU; farm_draw(); return;
		}
		if (k == K_OK || k == K_0) {
			if (farm_replay_playing()) { farm_replay_abort(); voice_stop(); }
			else if (!farm_replay_start()) ui_toast("No call to replay");
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_BATTERY) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK || k == K_P1 || k == K_P2) {
			farm_batt_set_stepdown(!farm_batt_stepdown_is_on());
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_GUARD) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) { farm_guard_set_on(!farm_guard_is_on()); farm_draw(); return; }
		if (k == K_HASH || k == K_STAR) { farm_guard_reset_state(); ui_toast("Guard counters reset"); farm_draw(); }
		return;
	}

	if (fv_mode == FV_RFI) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) { farm_rfi_set_on(!farm_rfi_is_on()); farm_draw(); return; }
		if (k == K_UP) { farm_rfi_set_thresh((int8_t)(farm_rfi_get_thresh() + 5)); farm_draw(); return; }
		if (k == K_DOWN) { farm_rfi_set_thresh((int8_t)(farm_rfi_get_thresh() - 5)); farm_draw(); return; }
		if (k == K_HASH || k == K_1) {
			if (radio_farm_move_next()) {
				const farm_move_t *mv = farm_move_state();
				char w[40], *p = put_s(w, "Fleet Move -> "); put_s(p, farm_ch_name[mv->target_idx & 3u]);
				toast_c(w, C_CYAN);
			} else ui_toast(radio_tx_why());
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_HOMING) {
		tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
		if (k == K_BACK) {
			if (farm_homing_active()) farm_homing_stop();
			fv_mode = FV_MENU; farm_draw(); return;
		}
		if (k == K_P1 || k == K_P2) {
			farm_homing_set_iv(farm_homing_get_iv() == 30 ? 60 : 30);
			farm_draw(); return;
		}
		if (!farm_homing_active()) {
			if (k == K_UP && nt)   { fv_tgt_sel = (fv_tgt_sel + nt - 1) % nt; farm_draw(); return; }
			if (k == K_DOWN && nt) { fv_tgt_sel = (fv_tgt_sel + 1) % nt; farm_draw(); return; }
			if (k == K_OK && nt) {
				farm_homing_start(tgts[fv_tgt_sel].id, radio_farm_ms());
				farm_draw();
			}
		} else {
			if (k == K_OK) { farm_homing_force_ping(); ui_toast("Homing ping queued"); farm_draw(); }
			else if ((k == K_UP || k == K_DOWN) && nt > 1) {
				fv_tgt_sel = (k == K_UP) ? (fv_tgt_sel + nt - 1) % nt : (fv_tgt_sel + 1) % nt;
				farm_homing_start(tgts[fv_tgt_sel].id, radio_farm_ms());
				farm_draw();
			}
		}
		return;
	}

	if (fv_mode == FV_MOVE) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_UP)   { fv_move_sel = (uint8_t)((fv_move_sel + FARM_CH_N - 1) % FARM_CH_N); farm_draw(); return; }
		if (k == K_DOWN) { fv_move_sel = (uint8_t)((fv_move_sel + 1) % FARM_CH_N); farm_draw(); return; }
		if (k == K_OK) {
			if (!radio_farm_start_move(fv_move_sel)) ui_toast(radio_tx_why());
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_SPEED) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_UP)   { fv_spd_row = (uint8_t)((fv_spd_row + 2) % 3); farm_draw(); return; }
		if (k == K_DOWN) { fv_spd_row = (uint8_t)((fv_spd_row + 1) % 3); farm_draw(); return; }
		if (k == K_OK) {
			if (fv_spd_row == 0) {
				static const uint8_t lims[7] = { 0, 10, 15, 20, 25, 35, 45 };
				uint8_t cur = farm_speed_get_limit(); int ci = 0;
				for (int i = 0; i < 7; i++) if (lims[i] == cur) { ci = i; break; }
				farm_speed_set_limit(lims[(ci + 1) % 7]);
			} else if (fv_spd_row == 1) {
				tgt_t tgts[16]; int nt = collect_targets(tgts, 16);
				if (nt > 0) {
					uint32_t cur = farm_speed_get_parent(); int ci = -1;
					for (int i = 0; i < nt; i++) if (tgts[i].id == cur) { ci = i; break; }
					farm_speed_set_parent(tgts[(ci + 1) % nt].id);
				}
			} else {
				farm_speed_reset_session();
				ui_toast("Session max reset");
			}
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_RANGE) {
		const farm_range_t *rg = farm_range_state();
		if (k == K_BACK) {
			if (fv_rng_typing) { fv_rng_typing = 0; fv_rng_deg_buf = 0; fv_rng_deg_cnt = 0; farm_draw(); return; }
			fv_mode = FV_MENU; farm_draw(); return;
		}
		if (fv_rng_row == 1 && k >= K_0 && k <= K_9) {
			if (!fv_rng_typing) { fv_rng_typing = 1; fv_rng_deg_buf = 0; fv_rng_deg_cnt = 0; }
			if (fv_rng_deg_cnt < 3) {
				fv_rng_deg_buf = (uint16_t)(fv_rng_deg_buf * 10u + (uint16_t)(k - K_0));
				fv_rng_deg_cnt++;
				if (fv_rng_deg_cnt == 3) {
					farm_range_set_fan(fv_rng_deg_buf % 360u, rg->fan_dist_idx, rg->fan_half_deg);
					fv_rng_typing = 0; fv_rng_deg_cnt = 0;
				}
			}
			farm_draw(); return;
		}
		if (k == K_HASH) {
			if (!gps.fix) { ui_toast("Need GPS to aim at WP"); return; }
			static uint8_t wp_aim;
			for (int t = 0; t < FARM_WP_N; t++) {
				int s = (wp_aim + t) % FARM_WP_N;
				const farm_wp_t *w = farm_wp_get(s);
				if (w && w->valid) {
					int br = geo_bearing_e5(gps.lat_e5, gps.lon_e5, w->lat_e5, w->lon_e5);
					farm_range_set_fan((uint16_t)br, rg->fan_dist_idx, rg->fan_half_deg);
					wp_aim = (uint8_t)((s + 1) % FARM_WP_N);
					char m[32], *p = put_s(m, "Aimed at "); put_s(p, farm_wp_names[s]);
					ui_toast(m); farm_draw(); return;
				}
			}
			ui_toast("No saved waypoints"); return;
		}
		if (k == K_UP)   { fv_rng_typing = 0; fv_rng_row = (uint8_t)((fv_rng_row + 3) % 4); farm_draw(); return; }
		if (k == K_DOWN) { fv_rng_typing = 0; fv_rng_row = (uint8_t)((fv_rng_row + 1) % 4); farm_draw(); return; }
		if (k == K_OK) {
			if (fv_rng_typing) {
				farm_range_set_fan(fv_rng_deg_buf % 360u, rg->fan_dist_idx, rg->fan_half_deg);
				fv_rng_typing = 0; fv_rng_deg_cnt = 0; farm_draw(); return;
			}
			if (fv_rng_row == 0) {
				if (rg->hot && rg->is_shooter) {
					if (!radio_send_range_cold()) ui_toast(radio_tx_why());
					else toast_c("RANGE COLD sent", C_GREEN);
				} else if (rg->hot && !rg->is_shooter) {
					farm_range_local_ack();
					radio_send_range_ack(rg->shooter_id);
					toast_c("RANGE HOT ACK sent", C_GREEN);
				} else {
					if (!radio_send_range_hot()) ui_toast(radio_tx_why());
					else toast_c("RANGE HOT broadcast!", C_RED);
				}
			} else if (fv_rng_row == 1) {
				if (gps.have_course) {
					farm_range_set_fan((uint16_t)(gps.hdg10 / 10u), rg->fan_dist_idx, rg->fan_half_deg);
					ui_toast("Bearing = GPS heading");
				} else ui_toast("Move for GPS hdg or type 0-9");
			} else if (fv_rng_row == 2) {
				farm_range_set_fan(rg->fan_bearing, (uint8_t)((rg->fan_dist_idx + 1) % 4), rg->fan_half_deg);
			} else {
				uint8_t nh = rg->fan_half_deg == 15 ? 30 : rg->fan_half_deg == 30 ? 45 : 15;
				farm_range_set_fan(rg->fan_bearing, rg->fan_dist_idx, nh);
			}
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_EMCON) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) {
			int nxt = !farm_emcon_is_on();
			farm_emcon_set(nxt);
			farm_draw();
			if (nxt) backlight(0);
			else { backlight(1); ui_toast("EMCON off"); }
		}
		return;
	}

	if (fv_mode == FV_ROT) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) {
			static const uint8_t pers[5] = { 0, 5, 10, 15, 30 };
			uint8_t cur = farm_rot_get_period(); int ci = 0;
			for (int i = 0; i < 5; i++) if (pers[i] == cur) { ci = i; break; }
			farm_rot_set_period(pers[(ci + 1) % 5]);
			farm_draw();
		}
		return;
	}

	if (fv_mode == FV_DF) {
		if (k == K_BACK) {
			if (fv_df_typing) { fv_df_typing = 0; fv_df_deg_buf = 0; fv_df_deg_cnt = 0; farm_draw(); return; }
			fv_mode = FV_MENU; farm_draw(); return;
		}
		if (k == K_STAR) { farm_df_set_null_mode(!farm_df_null_mode()); farm_draw(); return; }
		if (k == K_P2) { farm_df_clear(); fv_df_typing = 0; ui_toast("DF bearings cleared"); farm_draw(); return; }
		if (k == K_0 && !fv_df_typing) { farm_df_reset_peak(); farm_draw(); return; }
		if (k >= K_0 && k <= K_9) {
			if (!fv_df_typing) { fv_df_typing = 1; fv_df_deg_buf = 0; fv_df_deg_cnt = 0; }
			if (fv_df_deg_cnt < 3) {
				fv_df_deg_buf = (uint16_t)(fv_df_deg_buf * 10u + (uint16_t)(k - K_0));
				fv_df_deg_cnt++;
			}
			farm_draw(); return;
		}
		if (k == K_OK) {
			if (!gps.fix) { ui_toast("Need GPS fix"); return; }
			uint16_t br = 0;
			if (fv_df_typing) { br = fv_df_deg_buf % 360u; fv_df_typing = 0; fv_df_deg_cnt = 0; }
			else if (gps.have_course) br = (uint16_t)(gps.hdg10 / 10u);
			else { ui_toast("Walk for GPS hdg or type 0-9"); return; }
			farm_df_add(gps.lat_e5, gps.lon_e5, br);
			ui_toast("DF bearing recorded");
			farm_draw(); return;
		}
		if (k == K_HASH) {
			int cnt = farm_df_count();
			if (cnt < 2) { ui_toast("Need >= 2 bearings"); return; }
			farm_df_obs_t arr[FARM_DF_MAX];
			for (int i = 0; i < cnt; i++) arr[i] = *farm_df_obs(i);
			farm_df_res_t res;
			if (!farm_df_solve(arr, cnt, &res)) { ui_toast("No valid fix"); return; }
			farm_wp_set(FARM_WP_N - 1, res.lat_e5, res.lon_e5);
			char m[36], *p = put_s(m, "Saved to "); put_s(p, farm_wp_names[FARM_WP_N - 1]);
			toast_c(m, C_GREEN); farm_draw();
		}
		return;
	}

	if (fv_mode == FV_DURESS_PIN) {
		if (k == K_BACK) {
			if (fv_dpin_cnt) { fv_dpin_cnt--; farm_draw(); return; }
			fv_mode = FV_MENU; farm_draw(); return;
		}
		if (k == K_HASH) { farm_duress_pin_clear(); fv_dpin_cnt = 0; ui_toast("Duress PIN cleared"); farm_draw(); return; }
		if (k >= K_0 && k <= K_9 && fv_dpin_cnt < 4) {
			fv_dpin_buf[fv_dpin_cnt++] = (char)('0' + k - K_0);
			if (fv_dpin_cnt == 4) {
				farm_duress_pin_set(fv_dpin_buf);
				fv_dpin_cnt = 0;
				toast_c("Duress PIN saved", C_ORANGE);
			}
			farm_draw();
		}
		return;
	}
}

int farm_ui_key_intercept(int k)
{
	int handled = 0;
	uint32_t df = 0;
	if (farm_distress_rx_active(&df, 0, 0)) {
		int is_dur = farm_distress_rx_is_duress();
		farm_distress_rx_dismiss();
		beep_alarm_stop();
		if (is_dur) {
			ui_toast("Duress alert silenced (no ACK)");
		} else if (k == K_OK) {
			if (radio_send_distress(1)) toast_c("DISTRESS ACK sent", C_GREEN);
			else ui_toast(radio_tx_why());
		} else {
			ui_toast("Distress alert dismissed");
		}
		return 1;
	}
	{
		const farm_range_t *rg = farm_range_state();
		if (rg->intruder_active && (k == K_OK || k == K_BACK)) {
			farm_range_dismiss_intruder();
			beep_alarm_stop();
			ui_toast("Range intruder alarm dismissed");
			return 1;
		}
		if (rg->hot && !rg->is_shooter && !rg->acked_local && k == K_OK && !ui_is_app(A_FARM)) {
			farm_range_local_ack();
			radio_send_range_ack(rg->shooter_id);
			toast_c("RANGE HOT ACK sent", C_GREEN);
			return 1;
		}
	}
	if (fv_pin_guide_slot < FARM_WP_N && k == K_OK && ui_overlay_visible()) {
		fv_wp_sel = fv_pin_guide_slot;
		fv_pin_guide_slot = 0xFF;
		ui_enter_app_view(A_FARM);
		fv_mode = FV_WP_GUIDE;
		farm_draw();
		return 1;
	}
	if (fv_pin_guide_slot < FARM_WP_N && !ui_overlay_visible()) fv_pin_guide_slot = 0xFF;

	if (farm_bcn_target_active(0)) {
		farm_bcn_target_stop();
		ui_toast("Find beacon stopped");
		handled = 1;
	}
	if (farm_rfi_state()->alert_active && !ui_is_app(A_FARM)) {
		if (k == K_OK || k == K_HASH) {
			farm_rfi_dismiss();
			if (radio_farm_move_next()) {
				const farm_move_t *mv = farm_move_state();
				char w[48], *p = put_s(w, "Fleet move -> "); put_s(p, farm_ch_name[mv->target_idx & 3u]);
				toast_c(w, C_CYAN);
			} else {
				ui_toast(radio_tx_why());
			}
			return 1;
		}
		if (k == K_BACK) {
			farm_rfi_dismiss();
			ui_toast("RFI dismissed (re-arms 30s clr)");
			return 1;
		}
	}
	if (farm_replay_playing() && k == K_BACK && !(ui_is_app(A_FARM) && fv_mode == FV_REPLAY)) {
		farm_replay_abort();
		voice_stop();
		ui_toast("Replay stopped");
		return 1;
	}
	if (farm_watch_alert_active(0)) {
		farm_watch_alert_dismiss();
		beep_alarm_stop();
		ui_toast("Check-in alert dismissed");
		handled = 1;
	}
	return handled;
}

void farm_ui_tick(uint32_t ms, int raw_key)
{
	if (fv_cov_clr_arm && (fv_cov_clr_ms += ms) >= 3000u) fv_cov_clr_arm = 0;

	// 0a. Covert Duress: Status Ping long-press 1 (COPY) >= 1.5 s (screen shows normal COPY!)
	if (ui_is_app(A_FARM) && fv_mode == FV_STAT_SEND) {
		if (raw_key == K_1) {
			fv_copy_hold_ms += ms;
			if (fv_copy_hold_ms >= 1500u && !fv_copy_duress_armed) {
				fv_copy_duress_armed = 1;
				farm_duress_tx_start(radio_farm_ms());
				ui_toast("Status sent: COPY");
				fv_mode = FV_MENU;
				farm_draw();
			}
		} else {
			fv_copy_hold_ms = 0;
			fv_copy_duress_armed = 0;
		}
	} else {
		fv_copy_hold_ms = 0;
		fv_copy_duress_armed = 0;
	}
	// 0b. Hidden covert Duress cancel: hold 0 for 2 s inside Farm Tools -> Distress
	if (ui_is_app(A_FARM) && fv_mode == FV_DISTRESS && farm_duress_tx_active()) {
		if (raw_key == K_0) {
			fv_duress_cancel_ms += ms;
			if (fv_duress_cancel_ms >= 2000u) {
				fv_duress_cancel_ms = 0;
				farm_duress_tx_stop();
			}
		} else fv_duress_cancel_ms = 0;
	} else fv_duress_cancel_ms = 0;

	// 0. Distress 2-second deliberate hold (arm with OK, cancel with BACK)
	if (ui_is_app(A_FARM) && fv_mode == FV_DISTRESS) {
		int tx_on = farm_distress_tx_active();
		int want_key = tx_on ? K_BACK : K_OK;
		if (raw_key == want_key) {
			uint32_t prev = fv_distress_hold_ms;
			fv_distress_hold_ms += ms;
			if (fv_distress_hold_ms >= 2000u) {
				fv_distress_hold_ms = 0;
				if (tx_on) {
					farm_distress_tx_stop();
					toast_c("Distress canceled", C_ORANGE);
				} else {
					farm_distress_tx_start(radio_farm_ms());
					beep_tone(1800, 120); beep_done();
				}
				farm_draw();
			} else if ((fv_distress_hold_ms / 200u) != (prev / 200u)) {
				farm_draw();
			}
		} else if (fv_distress_hold_ms) {
			fv_distress_hold_ms = 0;
			farm_draw();
		}
	}

	// 1. Received Encrypted Distress Alarm (NEVER softened by Night Mode!)
	uint32_t dfrom = 0; int dgps = 0, denc = 0;
	if (farm_distress_rx_active(&dfrom, &dgps, &denc)) {
		fv_distress_alarm_ms += ms;
		if (fv_distress_alarm_ms >= 2200u) {
			fv_distress_alarm_ms = 0;
			beep_tone(2400, 120); beep_tone(1700, 120); beep_tone(2400, 120); beep_done();
			char w[80], nm[18], wh[24] = "";
			put_caller(nm, dfrom, 0);
			put_where(wh, dfrom);
			int is_dur = farm_distress_rx_is_duress();
			char *p = put_s(w, is_dur ? "DURESS: " : "DISTRESS: "); p = put_s(p, nm);
			if (wh[0]) { p = put_s(p, " "); p = put_s(p, wh); }
			p = put_s(p, is_dur ? "\nCOVERT - DO NOT ACK" : "\nOK=Send COPY ACK");
			toast_c(w, C_RED);
			ui_overlay_hold(2600);
		}
	} else {
		fv_distress_alarm_ms = 2200u;	// immediate alarm on next Distress RX
	}

	// 2. Check-In Watch missed alert
	uint32_t wid = 0;
	if (farm_watch_alert_take(&wid)) {
		beep_alarm_start();
		fv_alert_toast_ms = 2500u;
	}
	if (farm_watch_alert_active(&wid)) {
		fv_alert_toast_ms += ms;
		if (fv_alert_toast_ms >= 2500u) {
			fv_alert_toast_ms = 0;
			char w[80], nm[20], wh[24] = "";
			put_caller(nm, wid, 0);
			put_where(wh, wid);
			char *p = put_s(w, "CHECK-IN MISSED: ");
			p = put_s(p, nm); p = put_s(p, "\n");
			put_s(p, wh[0] ? wh : "No GPS");
			toast_c(w, C_RED);
		}
	}

	// 3. Geofence arrival / departure alert
	farm_gf_ev_t gev;
	if (farm_gf_take_event(&gev)) {
		farm_soft_chime(gev.arrived ? 1400 : 950, gev.arrived ? 1850 : 750);
		char w[64], nm[18], ms_s[10];
		put_caller(nm, gev.id, 0);
		put_mi10(ms_s, gev.mi10);
		char *p = put_s(w, nm);
		p = put_s(p, gev.arrived ? " arrived (" : " left (");
		p = put_s(p, ms_s); put_s(p, "mi)");
		toast_c(w, gev.arrived ? C_GREEN : C_ORANGE);
		ui_overlay_hold(3500);
	}

	// 4. UDP 4002 Farm Events UI toasts (Status, Echo, Distress ACK, Waypoint Share)
	if (dmr_farm_ev.seq != fv_fev_seq) {
		fv_fev_seq = dmr_farm_ev.seq;
		if (dmr_farm_ev.kind == 'S') {
			farm_soft_chime(1200, 1600);
			char w[80], nm[18], wh[24] = "", mot[18] = "";
			put_caller(nm, dmr_farm_ev.from, 0);
			put_where(wh, dmr_farm_ev.from);
			if (dmr_farm_ev.has_gps || dmr_farm_ev.spd_mph || dmr_farm_ev.hdg16 < 16)
				farm_motion_fmt(mot, dmr_farm_ev.spd_mph, dmr_farm_ev.hdg16);
			char *p = put_s(w, nm); p = put_s(p, ": ");
			p = put_s(p, farm_status_label(dmr_farm_ev.code));
			if (wh[0] || mot[0]) {
				p = put_s(p, "\n");
				if (wh[0]) p = put_s(p, wh);
				if (wh[0] && mot[0]) p = put_s(p, " ");
				if (mot[0]) put_s(p, mot);
			}
			ui_toast(w);
		} else if (dmr_farm_ev.kind == 'A') {
			char w[64], nm[20]; put_caller(nm, dmr_farm_ev.from, 0);
			char *p = put_s(w, nm); put_s(p, ": Delivered");
			ui_toast(w);
		} else if (dmr_farm_ev.kind == 'E') {
			farm_soft_chime(1500, 0);
			char w[64], nm[18], rs[8];
			put_caller(nm, dmr_farm_ev.from, 0);
			put_signed(rs, dmr_farm_ev.param);
			char *p = put_s(w, "Echo "); p = put_s(p, nm);
			p = put_s(p, ": "); p = put_s(p, rs); put_s(p, " dBm");
			toast_c(w, C_CYAN);
		} else if (dmr_farm_ev.kind == 'd') {
			farm_soft_chime(1400, 1900);
			char w[64], nm[18]; put_caller(nm, dmr_farm_ev.from, 0);
			char *p = put_s(w, "DISTRESS ACKED: "); put_s(p, nm);
			toast_c(w, C_GREEN);
			if (ui_is_app(A_FARM) && fv_mode == FV_DISTRESS) farm_draw();
		} else if (dmr_farm_ev.kind == 'W') {
			farm_soft_chime(1300, 1750);
			fv_pin_guide_slot = dmr_farm_ev.code;
			char w[80], wh[24] = "";
			if (gps.fix) {
				uint32_t m = geo_metres_e5(gps.lat_e5, gps.lon_e5, dmr_farm_ev.lat_e5, dmr_farm_ev.lon_e5);
				int b = geo_bearing_e5(gps.lat_e5, gps.lon_e5, dmr_farm_ev.lat_e5, dmr_farm_ev.lon_e5);
				char ms_s[10]; put_mi10(ms_s, (uint16_t)((m * 10u + 804u) / 1609u));
				char *q = put_s(wh, ms_s); q = put_s(q, "mi "); put_s(q, farm_dir8[((b + 22) / 45) & 7]);
			}
			char *p = put_s(w, "Pin: "); p = put_s(p, farm_wp_names[dmr_farm_ev.code % FARM_WP_N]);
			if (wh[0]) { p = put_s(p, " "); p = put_s(p, wh); }
			put_s(p, "\nOK=Guide");
			toast_c(w, C_CYAN);
			ui_overlay_hold(4500);
		} else if (dmr_farm_ev.kind == 'w') {
			char w[64], nm[18]; put_caller(nm, dmr_farm_ev.from, 0);
			char *p = put_s(w, "Pin sent to "); put_s(p, nm);
			toast_c(w, C_GREEN);
		} else if (dmr_farm_ev.kind == 'L') {
			if (ui_is_app(A_FARM) && fv_mode == FV_LINK) farm_draw();
		} else if (dmr_farm_ev.kind == 'Q') {
			char w[64], nm[18]; put_caller(nm, dmr_farm_ev.from, 0);
			char *p = put_s(w, "Fleet move -> "); p = put_s(p, farm_ch_name[dmr_farm_ev.code & 3u]);
			p = put_s(p, " (from "); p = put_s(p, nm); put_s(p, ")");
			toast_c(w, C_CYAN);
			ui_overlay_hold(3500);
		} else if (dmr_farm_ev.kind == 'V') {
			farm_soft_chime(1600, 1200);
			char w[80], nm[18], wh[24] = "";
			put_caller(nm, dmr_farm_ev.from, 0);
			put_where(wh, dmr_farm_ev.from);
			char *p = put_s(w, "SPEED "); p = put_u(p, dmr_farm_ev.spd_mph, 1, ' ');
			p = put_s(p, " mph: "); p = put_s(p, nm);
			if (wh[0]) { p = put_s(p, "\n"); put_s(p, wh); }
			toast_c(w, C_ORANGE);
			ui_overlay_hold(4000);
		} else if (dmr_farm_ev.kind == 'R') {
			if (!dmr_farm_ev.code) toast_c("RANGE COLD", C_GREEN);
		}
	}

	// 5. Auto-Sunset Night Mode periodic check (every 10 s)
	if ((fv_night_poll_ms += ms) >= 10000u) {
		fv_night_poll_ms = 0;
		if (farm_night_get_mode() == FARM_NIGHT_AUTO && gps.have_time) {
			int32_t la = gps.fix ? gps.lat_e5 : farm_wp_get(0)->lat_e5;
			int32_t lo = gps.fix ? gps.lon_e5 : farm_wp_get(0)->lon_e5;
			if (gps.fix || farm_wp_get(0)->valid) {
				farm_daylight_t dl;
				if (farm_daylight_calc(2000 + gps.year, gps.month, gps.day, gps.hour, gps.minute,
				                       current_tz_offset_min(), la, lo, &dl)) {
					if (farm_night_update_solar(dl.is_night))
						apply_night_backlight(farm_night_is_active());
				}
			}
		}
	}

	// 5b. 1.8-homestead14: Fleet Guard UNAUTH/REPLAY alert, RFI Watch alert, Live Homing arrival chime
	{
		uint32_t gsrc = 0; uint8_t gkind = 0;
		if (farm_guard_take_alert(&gsrc, &gkind)) {
			farm_soft_chime(1800, 1200);
			char w[64], *p = put_s(w, gkind == 2 ? "REPLAY ALERT: " : "UNAUTH RF: ");
			put_u(p, gsrc, 1, ' ');
			toast_c(w, C_RED);
			ui_overlay_hold(3500);
		}
		char rotr[36];
		if (radio_farm_take_rot_off_reason(rotr, sizeof rotr)) toast_c(rotr, C_ORANGE);
		if (farm_speed_take_beep()) {
			farm_soft_chime(1800, 1400);
			toast_c("SPEED LIMIT EXCEEDED!", C_ORANGE);
		}
		int16_t rdbm = 0;
		if (farm_rfi_take_alert(&rdbm)) {
			beep_tone(1900, 140); beep_done();
			fv_rfi_banner_ms = 2400u;
		}
		if (farm_rfi_state()->alert_active && !ui_is_app(A_FARM) && !farm_distress_rx_active(0, 0, 0)) {
			fv_rfi_banner_ms += ms;
			if (fv_rfi_banner_ms >= 2400u) {
				fv_rfi_banner_ms = 0;
				char w[64], ds[10]; put_signed(ds, farm_rfi_state()->peak_dbm);
				char *p = put_s(w, "RF JAM/RFI "); p = put_s(p, ds); put_s(p, " dBm\nOK:FleetMove Back:Clr");
				toast_c(w, C_RED);
				ui_overlay_hold(2600);
			}
		} else fv_rfi_banner_ms = 2400u;
		if (farm_range_take_hot_beep()) {
			beep_tone(1760, 140); beep_tone(2200, 160); beep_done();
			fv_rng_banner_ms = 2500u;
		}
		{
			const farm_range_t *rg = farm_range_state();
			if (rg->hot && !farm_distress_rx_active(0, 0, 0) && !ui_is_app(A_FARM)) {
				fv_rng_banner_ms += ms;
				if (fv_rng_banner_ms >= 2500u) {
					fv_rng_banner_ms = 0;
					if (rg->intruder_active) {
						beep_tone(2400, 140); beep_tone(1700, 140); beep_done();
						char w[72], nm[16]; put_caller(nm, rg->intruder_id, 0);
						char *p = put_s(w, "IN FIRING FAN: "); p = put_s(p, nm);
						p = put_s(p, " "); p = put_u(p, rg->intruder_dist_m, 1, ' '); put_s(p, "m!");
						toast_c(w, C_RED); ui_overlay_hold(2700);
					} else if (rg->in_fan) {
						beep_tone(2400, 150); beep_tone(1600, 150); beep_tone(2400, 150); beep_done();
						toast_c("DANGER: IN FIRING FAN!\nLEAVE RANGE NOW", C_RED);
						ui_overlay_hold(2700);
					} else {
						char w[64], nm[16]; put_caller(nm, rg->shooter_id, 0);
						char *p = put_s(w, "RANGE HOT ("); p = put_s(p, nm); p = put_s(p, ")");
						if (!rg->is_shooter && !rg->acked_local) put_s(p, "\nOK = ACK");
						toast_c(w, C_RED); ui_overlay_hold(2700);
					}
				}
			} else fv_rng_banner_ms = 2500u;
		}
		if (farm_homing_take_arrival_chime()) {
			farm_soft_chime(1600, 2200);
			toast_c("HOMING: ARRIVED (<50m)", C_GREEN);
			ui_overlay_hold(3500);
		}
	}

	// 6. Live screen refreshes (Find Radio, Link Check, Distress countdown, Waypoint Guide, homestead14 views)
	if (ui_is_app(A_FARM)) {
		if (fv_mode == FV_FIND_LIVE) {
			int hz = 0;
			if (farm_find_take_pulse_beep(&hz)) {
				if (!fv_find_mute && !rv.tx && !rv.rx) { beep_tone((uint32_t)hz, 75); beep_done(); }
				farm_draw();
				fv_live_ms = 0;
			} else if ((fv_live_ms += ms) >= 500u) { fv_live_ms = 0; fv_live_redraw(); }
		} else if (fv_mode == FV_LINK || fv_mode == FV_DISTRESS || fv_mode == FV_WP_GUIDE || fv_mode == FV_REPLAY || fv_mode == FV_BATTERY || fv_mode == FV_RFI || fv_mode == FV_HOMING || fv_mode == FV_MOVE || fv_mode == FV_SPEED || fv_mode == FV_RANGE || fv_mode == FV_ROT || fv_mode == FV_DF) {
			if ((fv_live_ms += ms) >= 500u) { fv_live_ms = 0; fv_live_redraw(); }
		}
	}
}
