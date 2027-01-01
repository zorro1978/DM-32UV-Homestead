// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32 (1.8-homestead14): Farm Tools app (Full Field Suite)
#include "farm_view.h"
#include "version.h"
#include "board.h"
#include "boot.h"
#include "chrome.h"
#include "contacts.h"
#include "dmr.h"
#include "farm.h"
#include "missed.h"
#include "fleetcheck.h"
#include "pcgeo.h"
static void draw_fleetcheck(void);
static uint8_t fv_fc_sel;
static uint8_t fv_mc_home, fv_mc_dark;
static void draw_missed(void);
#include "draw.h"
#include "fonts.h"
#include "format.h"
#include "geo.h"
#include "gfx.h"
#include "gps.h"
#include "overlay.h"
#include "preferences.h"
#include "radio.h"
#include "settings.h"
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
	FV_MESH,
	FV_VRELAY,
	FV_GODARK,
	FV_REKEY,
	FV_REACH,
	FV_PARKED,
	FV_RALLY,
	FV_SEC,
	FV_MISSED,
	FV_FLEETCHECK,
	FV_COMMAND,
	FV_PC_GEOFENCE,
};

#define FV_MENU_N 36
#define FV_MENU_VIS 6

static uint8_t fv_mode;
static int fv_sel, fv_top;
static int fv_cat = -1, fv_cat_sel, fv_cat_top, fv_cat_gps_seen = -1;
static uint8_t fv_cat_row[6], fv_cat_scroll[6], fv_help;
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
static uint8_t fv_ral_wp, fv_ral_cd;
static uint8_t fv_sec_tgt = 1, fv_sec_act = 1, fv_sec_confirm;
static uint8_t fv_spin_edit, fv_spin_cnt;
static char fv_spin_buf[5], fv_spin_first[5];
static uint32_t fv_panic_hold_ms;
static uint8_t fv_panic_confirm;
static uint32_t fv_park_back_ms;
static uint8_t fv_park_ovr;
// Base dashboard state: transient UI only, never changes relay or saved settings.
static uint8_t fv_cmd_sel, fv_cmd_detail, fv_cmd_shown;
static uint8_t fv_cmd_wx_pending, fv_cmd_wx_radio_was;
static uint32_t fv_cmd_wx_hz, fv_cmd_wx_ms, fv_cmd_wx_seen;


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
		backlight_set(lv[ui_setting(SET_BRIGHT)->v % 4], 15, dim_off);	// #330: same visible dim as Settings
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

static void fv19_header(const char *title, const char *sub);
static void fv19_softkeys(const char *l, const char *r);
static void fv_live_redraw(void);


static void fv_category_sync_sig(void);
/* Categorized informational menu. Legacy list and its dispatch remain the source
 * of existing behavior; the new table contains only approved ordinary rows. */
typedef struct { uint8_t old; const char *name, *help; } fv_cat_item_t;
static const fv_cat_item_t fv_calls[] = {
 {0,"Voice Replay","Listen to a recent call.\nREADY means audio exists.\nPlayback is local."},
 {33,"Missed Calls","See missed calls and age.\nNot all calls have audio."},
 {17,"Status Ping","Routine farm status notes.\nShows recipient and choices."},
 {13,"Activity Log","Recent radio activity.\nEntries show event and age."}
};
static const fv_cat_item_t fv_nav[] = {
 {9,"Waypoints","Saved places and labels.\nGPS readings are estimates."},
 {4,"Live Homing","Shows last reported\ndistance and direction.\nOld readings may be wrong."},
 {7,"Breadcrumbs","Recent GPS position trail.\nGaps may be missing fixes."},
 {6,"Geofence","Location boundary alerts.\nGPS can be inaccurate."},
 {34,"GPS Check","Checks GPS readings.\nGPS? means a suspect fix.\nDo not rely on it alone."}
};
static const fv_cat_item_t fv_safety[] = {
 {14,"Check-In Watch","Tracks routine check-ins.\nConfirm people are safe."},
 {19,"Speed Watch","Shows GPS speed readings.\nUse normal safety checks."},
 {31,"Rally Recall","Shows meeting status.\nConfirm status in person."}
};
static const fv_cat_item_t fv_health[] = {
 {5,"Link Check","Shows a radio link result.\nSignal is an estimate."},
 {35,"Fleet Check","Reviews fleet settings.\nDifferences flag a mismatch."},
 {15,"Coverage Map","Past reception observations.\nCoverage may change."},
 {11,"Echo Test","Shows an echo test mode.\nNot a coverage guarantee."},
 {16,"Find Radio","Helps locate a lost radio.\nCheck likely places too."}
};
static const fv_cat_item_t fv_display[] = {
 {1,"Battery Diagnostics","Idle/load voltage estimate.\nNot proof of pack health."},
 {10,"Daylight","Estimated sunrise and sunset.\nCheck the sky."},
 {12,"Night Mode","Screen and sound options\nfor darker conditions."}
};
static const fv_cat_item_t fv_admin[] = {
 {25,"Mesh","Displays message settings.\nDelivery is not assured."},
 {26,"Voice Relay","Displays voice settings.\nDelivery is not assured."},
 {29,"Reach / Relay","Shows reported connection\nstatus between radios."},
 {30,"Parked/Base Relay","Shows station status.\nReview current settings."},
 {18,"Fleet Move","Displays channel status.\nConfirm settings separately."},
 {2,"Fleet Guard","Displays access settings.\nNot a security guarantee."},
 {28,"Rekey","Displays key status.\nReview with administrator."}
};
#define FV_CAT_COUNT(a) ((int)(sizeof(a)/sizeof((a)[0])))
static const struct { const char *name; const fv_cat_item_t *items; int n; } fv_categories[] = {
 {"Calls & Messages",fv_calls,FV_CAT_COUNT(fv_calls)},
 {"Navigation",fv_nav,FV_CAT_COUNT(fv_nav)},
 {"Safety",fv_safety,FV_CAT_COUNT(fv_safety)},
 {"Radio Health",fv_health,FV_CAT_COUNT(fv_health)},
 {"Battery & Display",fv_display,FV_CAT_COUNT(fv_display)},
 {"Base & Administration",fv_admin,FV_CAT_COUNT(fv_admin)}
};
static const char *fv_cat_name(int i)
{
 if (i < 6) return fv_categories[i].name;
 return i == 6 ? "Other Tools" : "Distress";
}
static void fv_cat_text(const char *s,int y,int selected)
{
 char t[40]; strncpy(t,s,sizeof t-1);t[sizeof t-1]=0;
 color_t bg = selected ? FV_SEL : C_CARD, fg = selected ? C_WHITE : C_TEXT;
 const font_t *f = gfx_text_w(&f_med,t)<=SAFE_W-34 ? &f_med : &f_small;
 fit_dots(f,t,SAFE_W-34);
 gfx_item_t it={f,16,(int16_t)(y+(25-f->h)/2),fg,t};
 gfx_text_panel(8,y,SAFE_W-16,25,bg,&it,1);
}
static int fv_cat_is_toggle(int i)
{
 return fv_cat>=0&&fv_categories[fv_cat].items[i].old==34;
}
static void fv_cat_draw_row(int i,int selected,int top)
{
 int y=70+(i-top)*26;
 const char *name=fv_cat<0?fv_cat_name(i):fv_categories[fv_cat].items[i].name;
 char label[40];
 if(fv_cat_is_toggle(i)){
  int off=!!(farm_check_opts()&0x10);char *q=put_s(label,name);put_s(q,off?" OFF":" ON");name=label;
  if(!gfx_dry)fv_cat_gps_seen=off;
 }
 fv_cat_text(name,y,selected);
}
static void fv_cat_footer_text(const char *left)
{
 const char *right="Hold Back: Home";
 gfx_item_t it[2]={{&f_small,12,291,C_TEXT,left},{&f_tiny,(int16_t)(SAFE_W-12-gfx_text_w(&f_tiny,right)),293,C_TEXT,right}};
 gfx_fill(0,286,SAFE_W,1,C_SEP);
 gfx_text_panel(0,287,SAFE_W,SAFE_H-287,C_BG,it,2);
}
static void fv_cat_footer(int sel){fv_cat_footer_text(fv_cat_is_toggle(sel)?"OK: Toggle":"Select");}
static void draw_category_menu(void)
{
 int n=fv_cat<0?8:fv_categories[fv_cat].n;
 int sel=fv_cat<0?fv_cat_sel:fv_cat_row[fv_cat];
 const char *title=fv_cat<0?"Farm Tools":fv_categories[fv_cat].name;
 if(gfx_text_w(&f_big,title)>SAFE_W-12)title=fv_cat==5?"Base & Admin":fv_cat==0?"Calls & Msgs":fv_cat==4?"Battery":"Farm Tools";
 if(gfx_text_w(&f_big,title)>SAFE_W-12)title="Farm Tools";
 if (fv_help && fv_cat>=0) {
  const fv_cat_item_t *item=&fv_categories[fv_cat].items[sel];
  fv19_header("Help",item->name);
  gfx_fill(8,72,SAFE_W-16,190,C_CARD);
  const char *q=item->help; int y=95;
  while(*q && y<240){
   char line[40];int n=0,space=-1;
   while(q[n]&&q[n]!='\n'&&n<39){
    line[n]=q[n];line[n+1]=0;
    if(gfx_text_w(&f_small,line)>SAFE_W-36)break;
    if(q[n]==' ')space=n;
    n++;
   }
   if(q[n]&&q[n]!='\n'&&q[n]!=' '&&space>0)n=space;
   if(!n)n=1;
   line[n]=0;gfx_text(&f_small,18,y,line,C_TEXT,C_CARD);y+=26;q+=n;
   while(*q==' ')q++;
   if(*q=='\n')q++;
  }
  fv_cat_footer_text("Close help");return;
 }
 int top=fv_cat<0?fv_cat_top:fv_cat_scroll[fv_cat];
 if(sel<top)top=sel;
 if(sel>=top+8)top=sel-7;
 if(fv_cat<0)fv_cat_top=top;else fv_cat_scroll[fv_cat]=(uint8_t)top;
 fv19_header(title,fv_cat<0?"Choose a category":"Hold OK for help");
 for(int row=0;row<8;row++){
  int i=top+row,y=70+row*26;
  if(i>=n){gfx_fill(8,y,SAFE_W-16,25,C_BG);continue;}
  fv_cat_draw_row(i,i==sel,top);
 }
 fv_cat_footer(sel);
}
/* Called only from active Farm Tools tick. Static menus/help do not repaint;
 * the only live category value is GPS Check, refreshed on an actual change. */
static void fv_category_refresh(void)
{
 if (fv_mode!=FV_MENU || fv_cat!=1 || fv_help) return;
 if (fv_cat_gps_seen == !!(farm_check_opts()&0x10)) return;
 for(int i=0;i<fv_categories[1].n;i++)if(fv_cat_is_toggle(i)){
  fv_cat_draw_row(i,i==fv_cat_row[1],fv_cat_scroll[1]);fv_category_sync_sig();return;
 }
}
int farm_ui_help_pending(void)
{
 return fv_mode==FV_MENU&&fv_cat>=-1&&fv_cat<6;
}
void farm_ui_help_hold(void)
{
 if(!farm_ui_help_pending()||fv_cat<0)return;
 fv_help=!fv_help;farm_draw();
}
/* Return 1 if a menu key was consumed. Return 0 only for a deliberate
 * ordinary legacy row selection, which falls through to existing dispatch. */
static int fv_category_key(int k)
{
 if(fv_cat==-2) {
  if(k==K_BACK){fv_cat=-1;farm_draw();return 1;}
  return 0;
 }
 if(fv_help){if(k==K_BACK||k==K_OK){fv_help=0;farm_draw();}return 1;}
 if(k==K_BACK){if(fv_cat<0)ui_leave_app();else {fv_cat=-1;farm_draw();}return 1;}
 int n=fv_cat<0?8:fv_categories[fv_cat].n;
 int sel=fv_cat<0?fv_cat_sel:fv_cat_row[fv_cat];
 if(k==K_UP||k==K_DOWN){
  int old=sel;
  sel=(sel+n+(k==K_UP?-1:1))%n;
  if(fv_cat<0)fv_cat_sel=sel;else fv_cat_row[fv_cat]=(uint8_t)sel;
  if(sel==old)return 1;
  int top=fv_cat<0?fv_cat_top:fv_cat_scroll[fv_cat];
  if(sel<top||sel>=top+8||old<top||old>=top+8){farm_draw();return 1;}
  fv_cat_draw_row(old,0,top);fv_cat_draw_row(sel,1,top);
  if(fv_cat_is_toggle(old)!=fv_cat_is_toggle(sel))fv_cat_footer(sel);
  fv_category_sync_sig();return 1;
 }
 if(k!=K_OK)return 1;
 if(fv_cat<0){
  if(sel<6){fv_cat=sel;farm_draw();return 1;}
  if(sel==6){fv_cat=-2;fv_sel=0;fv_top=0;farm_draw();return 1;}
  fv_sel=8;return 0; /* existing Distress screen, no action */
 }
 fv_sel=fv_categories[fv_cat].items[sel].old;
 return 0;
}

static void draw_menu(void)
{
	static const char *const items[FV_MENU_N] = {
		"Voice Replay", "Battery Diag", "Fleet Guard", "RFI Watch", "Live Homing",
		"Link Check", "Geofence", "Breadcrumbs", "Distress",
		"Waypoints", "Daylight", "Echo Test", "Night Mode",
		"Activity Log", "Check-In Watch", "Coverage Map", "Find Radio", "Status Ping",
		"Fleet Move", "Speed Watch", "Range HOT/COLD", "EMCON (Dark)", "Ch Rotation", "DF Fix (3-Brg)", "Duress PIN",
		"Mesh", "Voice Relay", "Fleet Go Dark", "Rekey",
		"Reach / Relay", "Parked Relay", "Rally Recall", "Stun / Wipe", "Missed Calls", "GPS Check", "Fleet Check"
	};
	if (fv_sel < fv_top) fv_top = fv_sel;
	if (fv_sel >= fv_top + FV_MENU_VIS) fv_top = fv_sel - FV_MENU_VIS + 1;

	char sub[40], *sp = put_s(sub, WAVEX_VERSION "  ");
	sp = put_u(sp, (uint32_t)(fv_sel + 1), 1, ' ');
	sp = put_s(sp, "/");
	sp = put_u(sp, FV_MENU_N, 1, ' ');
	if (farm_night_is_active()) put_s(sp, "  NIGHT");
	fv19_header("Farm Tools", sub);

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
		case 25:
			if (farm_mesh_is_on()) {
				char *q = put_s(r, "H"); put_u(q, farm_mesh_get_hops(), 1, ' ');
				rc = C_GREEN;
			} else strcpy(r, "Off");
			break;
		case 26:
			strcpy(r, farm_vrelay_is_on() ? "ON" : "Off");
			if (farm_vrelay_is_on()) rc = C_ORANGE;
			break;
		case 27: {
			const farm_godark_t *gd = farm_godark_state();
			if (farm_emcon_is_on()) { strcpy(r, "DARK"); rc = C_RED; }
			else if (gd->sched_on) { strcpy(r, "Sched"); rc = C_CYAN; }
			else strcpy(r, "Fleet");
			break;
		}
		case 28: {
			farm_rekey_info_t rk; farm_rekey_info(&rk, 0, 0);
			if (rk.state == FARM_RK_OFFERING) { strcpy(r, "OFFER"); rc = C_YELLOW; }
			else if (rk.state == FARM_RK_COMMITTING) { strcpy(r, "COMM"); rc = C_ORANGE; }
			else if (rk.rot_period_days) { char *q = put_u(r, rk.rot_period_days, 1, ' '); put_s(q, "d"); rc = C_CYAN; }
			else { char *q = put_s(r, "S"); put_u(q, (uint32_t)(rk.active_slot + 1), 1, ' '); rc = C_GREEN; }
			break;
		}
		case 29: {
			uint32_t pr = farm_nbr_active_parked_relay(radio_farm_ms());
			int ps = pr ? farm_fleet_is_member(pr) : -1;
			if (ps >= 0) {
				farm_reach_t rc2; farm_nbr_reach(saved.dmr_id, ps, radio_farm_ms(), &rc2);
				char *q = put_s(r, rc2.is_parked == 2 ? "B:R" : "Rly:R");
				put_u(q, (uint32_t)(ps + 1), 1, ' ');
				rc = rc2.is_parked == 2 ? C_CYAN : C_ORANGE;
			} else strcpy(r, "Fleet");
			break;
		}
		case 30: {
			const farm_parked_t *pk = farm_parked_state();
			static const char *const pm[4] = { "Off", "Ask", "Auto", "BASE" };
			if (pk->state == FARM_PARK_ST_ACTIVE) { strcpy(r, pk->is_base ? "BASE" : "ON"); rc = pk->is_base ? C_CYAN : C_GREEN; }
			else { strcpy(r, pm[pk->mode < 4 ? pk->mode : 1]); if (pk->mode == FARM_PARK_BASE) rc = C_CYAN; }
			break;
		}
		case 31: {
			const farm_rally_t *rl = farm_rally_state();
			if (rl->active) { strcpy(r, "ACTIVE"); rc = C_RED; }
			else strcpy(r, "Ready");
			break;
		}
		case 32: {
			if (farm_sec_is_stunned()) { strcpy(r, "STUN"); rc = C_RED; }
			else if (farm_sec_untrust_mask()) { strcpy(r, "Guard"); rc = C_ORANGE; }
			else strcpy(r, "Cmd");
			break;
		}
		case 33:
			if (mc_count()) put_u(r, (uint32_t)mc_count(), 1, ' ');
			else strcpy(r, "None");
			break;
		case 34:
			strcpy(r, gps_check_enabled() ? "ON" : "Off");
			if (!gps_check_enabled()) rc = C_DIM;
			break;
		case 35: {
			int bad = 0;
			for (int k = 0; k < fc_count(); k++) if (fc_get(k)->diff) bad++;
			if (farm_check_opts() & 0x20) strcpy(r, "Off");
			else if (bad) { put_u(r, (uint32_t)bad, 1, ' '); strcpy(r + strlen(r), " differ"); rc = C_ORANGE; }
			else strcpy(r, "ON");
			break;
		}
		default:
			strcpy(r, "1-Key");
			break;
		}
		int rw = gfx_text_w(&f_tiny, r);
		gfx_text_panel(8, y, SAFE_W - 16, 31, bg, (gfx_item_t[]){
			{ &f_small, 14, (int16_t)(y + 7), fg, items[i] },
			{ &f_tiny, (int16_t)(SAFE_W - 14 - rw), (int16_t)(y + 10), rc, r }
		}, 2);
	}
	fv19_softkeys("Select", "Back");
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
	put_s(tp, "  1: PC zones");
	gfx_text(&f_tiny, 14, 250, tr, C_DIM, C_CARD);
	draw_softkeys("Change", "Back");
}

// PC-supplied local boundaries: independent of the older received-radio circle.
static void draw_pc_geofence(void)
{
 fv19_header("PC Zones", "USB sync from Homestead PC");
 int n=pg_count(), mismatch=pg_owner()&&pg_owner()!=radio_dmr_id_now();
 const char *summary=(!pg_storage_ready()?"Storage locked":mismatch?"Radio ID changed":pg_paused()?"Paused until reboot":!n?"No zones loaded":!gps_zone_good()?"Waiting for GPS": "Local GPS enabled");
 gfx_text_box(&f_small,8,67,SAFE_W-16,19,6,1,summary,(n&&gps_zone_good()&&!mismatch&&!pg_paused())?C_GREEN:C_DIM,C_BG);
 for(int i=0;i<PG_ZONES;i++){
   int y=88+i*37;char name[13];if(!pg_name(i,name)){gfx_text_box(&f_tiny,8,y,SAFE_W-16,35,6,10,"--",C_DIM,C_CARD);continue;}
   int v=pg_state(i);const char *state=v==PG_INSIDE?"Inside":v==PG_OUTSIDE?"Outside":v==PG_EDGE?"At edge":"Unknown";
   gfx_item_t it[2]={{&f_small,14,(int16_t)(y+4),C_TEXT,name},{&f_tiny,14,(int16_t)(y+21),v==PG_INSIDE?C_GREEN:v==PG_OUTSIDE?C_ORANGE:C_DIM,state}};
   gfx_text_panel(8,y,SAFE_W-16,35,C_CARD,it,2);
 }
 int li,la;char last[32],nm[13];const char *note="3 good fixes to confirm";
 if(pg_last(&li,&la)&&pg_name(li,nm)){char *p=put_s(last,la?"Last in: ":"Last out: ");put_s(p,nm);note=last;}
 gfx_text_box(&f_tiny,8,240,SAFE_W-16,17,6,5,note,C_DIM,C_BG);
 gfx_text_box(&f_tiny,8,257,SAFE_W-16,16,6,3,"GPS is advisory only",C_DIM,C_BG);
 fv19_softkeys(pg_paused()?"Resume":"Pause","Back");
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
	mc_view(0);
	fv_mc_home = 0;
	farm_cov_init();
	fv_mode = FV_MENU;
	fv_sel = 0; fv_top = 0;
	fv_cat=-1;fv_cat_sel=0;fv_cat_top=0;fv_help=0;memset(fv_cat_row,0,sizeof fv_cat_row);memset(fv_cat_scroll,0,sizeof fv_cat_scroll);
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

static void draw_mesh(void)
{
	farm_mesh_info_t mi; farm_mesh_info(&mi);
	draw_header_box("Farm Mesh", "OK:Toggle  Up/Dn:Hops");
	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);
	gfx_text_c(&f_big, SAFE_W / 2, 82, mi.on ? "MESH ON" : "MESH OFF", mi.on ? C_GREEN : C_DIM, C_CARD);
	char ln[40], *p;
	p = put_s(ln, "Hop limit: "); p = put_u(p, mi.hop_limit, 1, ' '); put_s(p, "  (1-4)");
	gfx_text_c(&f_small, SAFE_W / 2, 122, ln, C_CYAN, C_CARD);
	p = put_s(ln, "Relayed: "); p = put_u(p, mi.relayed_cnt, 1, ' ');
	p = put_s(p, "  Skip: "); put_u(p, mi.cancelled_cnt, 1, ' ');
	gfx_text(&f_tiny, 16, 152, ln, C_TEXT, C_CARD);
	p = put_s(ln, "Dedup: "); p = put_u(p, mi.dedup_drops, 1, ' ');
	p = put_s(p, "  Q: "); put_u(p, mi.queued, 1, ' ');
	gfx_text(&f_tiny, 16, 172, ln, C_DIM, C_CARD);
	if (mi.last_rcpt_dst) {
		p = put_s(ln, "Receipt "); p = put_u(p, mi.last_rcpt_dst, 1, ' ');
		put_s(p, mi.last_rcpt_ok ? " [OK]" : " ...");
		gfx_text(&f_tiny, 16, 194, ln, mi.last_rcpt_ok ? C_GREEN : C_YELLOW, C_CARD);
	} else {
		gfx_text(&f_tiny, 16, 194, "Managed flood 300-1500ms", C_DIM, C_CARD);
	}
	gfx_text(&f_tiny, 16, 216, "EMCON allows Distress/Duress", C_DIM, C_CARD);
	draw_softkeys(mi.on ? "Turn Off" : "Turn On", "Back");
}

static void draw_vrelay(void)
{
	farm_vrelay_info_t vi; farm_vrelay_info(&vi);
	draw_header_box("Voice Relay", "Store & Fwd DMR (max 8s)");
	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);
	gfx_text_c(&f_big, SAFE_W / 2, 82, vi.on ? "RELAY ON" : "RELAY OFF", vi.on ? C_ORANGE : C_DIM, C_CARD);
	static const char *const st_lbl[4] = { "Idle", "Recording...", "Holdoff...", "Transmitting" };
	char ln[40], *p;
	p = put_s(ln, "State: "); put_s(p, st_lbl[vi.state & 3u]);
	gfx_text_c(&f_small, SAFE_W / 2, 122, ln, vi.state ? C_YELLOW : C_CYAN, C_CARD);
	p = put_s(ln, "Relayed calls: "); put_u(p, vi.relayed_cnt, 1, ' ');
	gfx_text(&f_tiny, 16, 154, ln, C_TEXT, C_CARD);
	if (vi.last_frames) {
		uint32_t s10 = (uint32_t)vi.last_frames / 5u;
		p = put_s(ln, "Last: "); p = put_u(p, s10 / 10u, 1, ' '); *p++ = '.'; *p++ = (char)('0' + (s10 % 10u));
		put_s(p, vi.clipped ? "s (Clipped at 8s)" : "s");
		gfx_text(&f_tiny, 16, 176, ln, vi.clipped ? C_ORANGE : C_GREEN, C_CARD);
	}
	gfx_text(&f_tiny, 16, 202, "Enable on 1 relay radio only.", C_DIM, C_CARD);
	gfx_text(&f_tiny, 16, 220, "Re-encrypts AES; EMCON blocks.", C_DIM, C_CARD);
	draw_softkeys(vi.on ? "Turn Off" : "Turn On", "Back");
}

static void draw_godark(void)
{
	const farm_godark_t *gd = farm_godark_state();
	draw_header_box("Fleet Go Dark", "OK:Dark *:Silent #:Light");
	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);
	int loc_dark = farm_emcon_is_on();
	gfx_text_c(&f_small, SAFE_W / 2, 78, loc_dark ? "LOCAL: EMCON DARK" : "LOCAL: NORMAL", loc_dark ? C_RED : C_GREEN, C_CARD);

	const char *st = gd->active ? (gd->go_light ? "Sending GO LIGHT..." : gd->silent ? "Sending SILENT DARK..." : "Sending GO DARK...")
	               : gd->done ? (gd->go_light ? "GO LIGHT sent (3x)" : gd->silent ? "SILENT DARK sent" : "GO DARK sent (3x)")
	               : "Ready (WXG 3x AES)";
	gfx_text_c(&f_tiny, SAFE_W / 2, 102, st, gd->active ? C_YELLOW : C_CYAN, C_CARD);

	gfx_text(&f_tiny, 16, 126, "Confirmed:", C_DIM, C_CARD);
	for (int i = 0; i < FARM_FLEET_N; i++) {
		char tag[4] = { 'R', (char)('1' + i), 0, 0 };
		int acked = (gd->ack_mask & (1u << i)) != 0;
		int x = 16 + i * 42;
		gfx_fill(x, 144, 36, 24, acked ? C_GREEN : C_BG);
		gfx_text(&f_small, x + 8, 148, tag, acked ? C_BG : C_DIM, acked ? C_GREEN : C_BG);
	}

	char sc[40], *p = put_s(sc, "Window: ");
	if (gd->sched_on) {
		p = put_u(p, gd->sched_start_hh, 2, '0'); p = put_s(p, ":00-");
		p = put_u(p, gd->sched_end_hh, 2, '0'); put_s(p, ":00");
	} else put_s(p, "Off (Up/Dn)");
	gfx_text(&f_tiny, 16, 182, sc, gd->sched_on ? C_CYAN : C_DIM, C_CARD);
	gfx_text(&f_tiny, 16, 204, "OK=Dark  *=Silent(no ACK)", C_DIM, C_CARD);
	gfx_text(&f_tiny, 16, 222, "#=Go Light  Up/Dn=Window", C_DIM, C_CARD);
	draw_softkeys("Go Dark", "Back");
}

static void draw_rekey(void)
{
	uint64_t utc_s = (gps.have_time && gps.tod_ok) ? farm_utc_epoch_s(2000 + gps.year, gps.month, gps.day, gps.hour, gps.minute, gps.second) : 0;
	farm_rekey_info_t rk;
	farm_rekey_info(&rk, gps.have_time && gps.tod_ok, utc_s);
	draw_header_box("Key Rot / Rekey", "OK:OTA Rekey #:Abort Up/Dn:Rot");
	gfx_fill(8, 70, SAFE_W - 16, 192, C_CARD);

	char ln[44], *p;
	p = put_s(ln, "Slot "); p = put_u(p, (uint32_t)(rk.active_slot + 1), 1, ' ');
	p = put_s(p, "  FP:"); put_s(p, rk.active_fp);
	gfx_text(&f_tiny, 14, 78, ln, C_GREEN, C_CARD);

	p = put_s(ln, "Rot: ");
	if (rk.rot_period_days) { p = put_u(p, rk.rot_period_days, 1, ' '); p = put_s(p, "d"); }
	else p = put_s(p, "Off");
	if (rk.grace_active) put_s(p, "  [24h Grace RX]");
	gfx_text(&f_tiny, 14, 98, ln, rk.rot_period_days ? C_CYAN : C_DIM, C_CARD);

	static const char *const rks[5] = { "OTA: Idle", "OTA: Sending OFFER...", "OTA: COMMITTING...", "OTA: Rekey DONE", "OTA: Aborted" };
	gfx_text(&f_small, 14, 120, rks[rk.state < 5 ? rk.state : 0],
	         rk.state == FARM_RK_DONE ? C_GREEN : rk.state == FARM_RK_ABORTED ? C_RED : rk.state ? C_YELLOW : C_TEXT, C_CARD);

	for (int i = 0; i < FARM_FLEET_N; i++) {
		char tag[4] = { 'R', (char)('1' + i), 0, 0 };
		int acked = (rk.ack_mask & (1u << i)) != 0;
		int tgt = (rk.target_mask & (1u << i)) != 0;
		int x = 16 + i * 42;
		color_t bg = acked ? C_GREEN : tgt ? C_ORANGE : C_BG;
		color_t fg = (acked || tgt) ? C_BG : C_DIM;
		gfx_fill(x, 146, 36, 24, bg);
		gfx_text(&f_small, x + 8, 150, tag, fg, bg);
	}

	if (rk.staged_valid) {
		p = put_s(ln, "Staged S"); p = put_u(p, (uint32_t)(rk.staged_slot + 1), 1, ' ');
		p = put_s(p, " FP:"); put_s(p, rk.staged_fp);
		gfx_text(&f_tiny, 14, 182, ln, C_YELLOW, C_CARD);
	} else {
		gfx_text(&f_tiny, 14, 182, "Keys never shown on screen.", C_DIM, C_CARD);
	}
	gfx_text(&f_tiny, 14, 204, "Commits only after ALL ACK.", C_DIM, C_CARD);
	gfx_text(&f_tiny, 14, 222, "#=Abort safe before commit.", C_DIM, C_CARD);
	draw_softkeys("OTA Rekey", "Back");
}

// ---- 1.8-homestead19: Reach & Smart Relay Pick ----
static void draw_reach(void)
{
	uint32_t now = radio_farm_ms();
	uint32_t me = saved.dmr_id;
	draw_header_box("Reach / Relay", "OK:Send Beacon  Smart Relay");
	gfx_fill(8, 70, SAFE_W - 16, 152, C_CARD);

	for (int i = 0; i < FARM_FLEET_N; i++) {
		int y = 76 + i * 28;
		farm_reach_t rc;
		farm_nbr_reach(me, i, now, &rc);
		char ln[40], *p = put_s(ln, "R");
		p = put_u(p, (uint32_t)(i + 1), 1, ' ');
		p = put_s(p, " ");
		color_t c = C_DIM;
		if (rc.kind == FARM_REACH_ME) {
			p = put_s(p, "This radio"); c = C_CYAN;
		} else if (rc.untrusted) {
			p = put_s(p, "UNTRUSTED"); c = C_RED;
		} else if (rc.kind == FARM_REACH_DIRECT) {
			char ds[8]; put_signed(ds, rc.rssi_dbm);
			p = put_s(p, "Direct "); p = put_s(p, ds);
			c = rc.rssi_dbm >= -95 ? C_GREEN : C_YELLOW;
		} else if (rc.kind == FARM_REACH_VIA) {
			char ds[8]; put_signed(ds, rc.rssi_dbm);
			p = put_s(p, "Via R"); p = put_u(p, (uint32_t)(rc.via_slot + 1), 1, ' ');
			p = put_s(p, " "); p = put_s(p, ds);
			c = C_CYAN;
		} else {
			p = put_s(p, "Unreachable"); c = C_DIM;
		}
		if (rc.is_parked == 2) put_s(p, " [BASE]");
		else if (rc.is_parked == 1) put_s(p, " [RLY]");
		gfx_text(&f_tiny, 14, y + 4, ln, c, C_CARD);
		if (rc.batt_pct > 0 && rc.kind != FARM_REACH_ME) {
			char b[8]; char *bp = put_u(b, rc.batt_pct, 1, ' '); put_s(bp, "%");
			int bw = gfx_text_w(&f_tiny, b);
			gfx_text(&f_tiny, SAFE_W - 14 - bw, y + 4, b, rc.batt_pct < 20 ? C_RED : C_DIM, C_CARD);
		}
	}

	// Bottom delivery receipt status bar
	farm_rel_status_t rs; farm_rel_status(&rs);
	gfx_fill(8, 228, SAFE_W - 16, 48, C_CARD);
	char st[44], *sp = put_s(st, "Last TX: ");
	color_t sc = C_DIM;
	if (rs.state == FARM_REL_DELIVERED) {
		int ds = farm_fleet_is_member(rs.dst);
		if (ds >= 0) { sp = put_s(sp, "R"); sp = put_u(sp, (uint32_t)(ds + 1), 1, ' '); sp = put_s(sp, " OK "); }
		if (rs.via_slot >= 1 && rs.via_slot <= 5) {
			sp = put_s(sp, "via R"); sp = put_u(sp, rs.via_slot, 1, ' ');
			if (rs.via_rssi < 0) { char db[8]; put_signed(db, rs.via_rssi); sp = put_s(sp, " ("); sp = put_s(sp, db); put_s(sp, ")"); }
		} else put_s(sp, "direct");
		sc = C_GREEN;
	} else if (rs.state == FARM_REL_WAIT) {
		sp = put_s(sp, "Retry "); sp = put_u(sp, rs.tries, 1, ' '); sp = put_s(sp, "/3");
		if (rs.via_slot >= 1 && rs.via_slot <= 5) { sp = put_s(sp, " via R"); put_u(sp, rs.via_slot, 1, ' '); }
		sc = C_YELLOW;
	} else if (rs.state == FARM_REL_FAILED) {
		put_s(sp, "NOT DELIVERED"); sc = C_RED;
	} else {
		put_s(sp, "Idle (auto-pick ready)");
	}
	gfx_text(&f_tiny, 14, 236, st, sc, C_CARD);
	gfx_text(&f_tiny, 14, 254, "Skips <20% batt or >10m stale", C_DIM, C_CARD);
	draw_softkeys("Beacon", "Back");
}

// ---- 1.8-homestead19g: Base Command Center (display only) ----
// 1.8-homestead19i: Base mode opens on the Base Relay screen; the Command Center is reached with key 5
static void base_relay_open(void)
{
	fv_cmd_shown = 1;
	fv_cmd_detail = 0;
	fv_mode = FV_PARKED;
	farm_draw();
}

static void command_open(void)
{
	fv_cmd_shown = 1;
	fv_cmd_detail = 0;
	fv_mode = FV_COMMAND;
	farm_draw();
}

int farm_ui_base_page(void)
{
	if (!ui_is_app(A_FARM) || !farm_parked_is_base()) return 0;
	if (fv_mode == FV_COMMAND) return fv_cmd_detail ? 2 : 1;
	return fv_mode == FV_PARKED ? 3 : 0;
}
int farm_ui_command_wx_pending(void) { return fv_cmd_wx_pending; }

static void command_wx_note(uint32_t hz)
{
	fv_cmd_wx_hz = hz;
	fv_cmd_wx_ms = radio_farm_ms();
	fv_cmd_wx_pending = 1;
}

static void command_distance(char *out, uint32_t m)
{
	if (m == FARM_CMD_DIST_UNKNOWN) { put_s(out, "--"); return; }
	if (m < 161u) {
		uint32_t ft = ((m * 328u + 500u) / 1000u) * 10u;
		if (ft < 10u) { put_s(out, "<10ft"); return; }
		put_s(put_u(out, ft, 1, ' '), "ft");
	} else {
		uint32_t mi10 = (m * 10u + 804u) / 1609u;
		put_s(put_fix(out, (int32_t)mi10, 1), "mi");
	}
}

typedef struct {
	farm_cmd_pos_t pos;
	uint32_t age;
	uint8_t local, trusted, seen, battery, has_pos;
	int8_t rssi;
} command_row_t;

static void command_row(int slot, int origin, int32_t la, int32_t lo, uint32_t now, command_row_t *r)
{
	memset(r, 0, sizeof *r);
	r->pos.metres = FARM_CMD_DIST_UNKNOWN;
	uint32_t id = farm_fleet_slot_id(slot);
	r->local = id == radio_dmr_id_now();
	r->trusted = (uint8_t)farm_fleet_is_trusted(id);
	if (r->local) { r->battery = rv.battery; return; }
	if (!r->trusted) return;
	const farm_nbr_t *n = farm_nbr_entry(slot);
	if (n && (n->flags & FARM_NBR_FLAG_VALID)) {
		r->seen = 1; r->age = now == 0 && n->last_seen_ms == 1 ? 0 : now - n->last_seen_ms;
		r->battery = n->batt_pct; r->rssi = n->rssi_dbm;
	}
	r->has_pos = (uint8_t)farm_cmd_position(slot, origin, la, lo, now, &r->pos);
	if (r->has_pos && (!r->seen || r->pos.age_ms < r->age)) { r->seen = 1; r->age = r->pos.age_ms; }
}

static color_t command_status(const command_row_t *r)
{
	if (!r->trusted && !r->local) return C_DIM;
	if (r->local) return C_CYAN;
	if (!r->seen) return C_DIM;
	if (r->age > FARM_NBR_STALE_MS) return C_RED;
	if (r->battery && r->battery < 20) return C_ORANGE;
	return C_GREEN;
}

static void command_footer(uint32_t now)
{
	char last[54], age[12], wx[42], *p;
	p = put_s(last, "Last DMR: ");
	if (!dmr_last.src) put_s(p, "None");
	else if (dmr_last.alias[0]) put_s(p, dmr_last.alias);
	else put_caller(p, dmr_last.src, 0);
	put_s(age, "");
	if (dmr_last.src) { if (dmr_last.active) put_s(age, "RX"); else radio_fmt_age(dmr_last.age_ms, age); }
	fit_dots(&f_tiny, last, SAFE_W - 28 - gfx_text_w(&f_tiny, age));
	gfx_text_panel(8, 207, SAFE_W - 16, 23, C_CARD, (gfx_item_t[]){
		{ &f_tiny, 12, 213, C_TEXT, last },
		{ &f_tiny, (int16_t)(SAFE_W - 12 - gfx_text_w(&f_tiny, age)), 213, C_CYAN, age }
	}, 2);
	if (fv_cmd_wx_pending) {
		p = put_s(wx, "WX ALERT ");
		if (fv_cmd_wx_hz) p = put_s(put_freq(p, fv_cmd_wx_hz, 3), " ");
		put_age_short(p, now - fv_cmd_wx_ms);
	} else {
		farm_wx_info_t wi; farm_wx_info(&wi);
		put_s(wx, wi.on ? (wi.dwelling ? "WX: Listening" : "WX: Periodic watch") : "WX: Watch off");
	}
	fit_dots(&f_small, wx, SAFE_W - 24);
	gfx_text_panel(8, 233, SAFE_W - 16, 29, fv_cmd_wx_pending ? C_CARD : C_BG,
		(gfx_item_t[]){{ &f_small, 12, 239, fv_cmd_wx_pending ? C_ORANGE : C_DIM, wx }}, 1);
	gfx_text_panel(8, 264, SAFE_W - 16, 19, C_BG, (gfx_item_t[]){
		{ &f_tiny, 12, 267, C_DIM, fv_cmd_wx_pending ? "5/Back:Relay  4:WX Ack" : "5/Back:Relay  * old GPS" }
	}, 1);
}

static void draw_command(void)
{
	int32_t la = gps.lat_e5, lo = gps.lon_e5;
	int origin = farm_cmd_origin(gps.fix && !gps_check_suspect(), &la, &lo);
	uint32_t now = radio_farm_ms();
	char sub[36], *p = put_s(sub, "BASE ACTIVE  ");
	p = put_s(p, origin == FARM_CMD_GPS_ORIGIN ? "GPS" : origin == FARM_CMD_HOME_ORIGIN ? "Home" : "No base GPS");
	if (rv.battery_mv) { p = put_s(p, "  "); p = put_fix(p, rv.battery_mv / 10u, 2); put_s(p, "V"); }
	fv19_header("Base Command", sub);
	if (fv_cmd_detail) {
		command_row_t r; command_row(fv_cmd_sel, origin, la, lo, now, &r);
		char a[32], b[32], c[32], d[32], e[32];
		p = put_s(a, "R"); p = put_u(p, fv_cmd_sel + 1u, 1, ' '); p = put_s(p, "  ID "); put_u(p, farm_fleet_slot_id(fv_cmd_sel), 1, ' ');
		p = put_s(b, "Battery: "); if (r.battery || r.local) put_s(put_u(p, r.battery, 1, ' '), "%"); else put_s(p, "--");
		p = put_s(c, "Last heard: "); if (r.local) put_s(p, "Local base"); else if (r.seen) put_age_short(p, r.age); else put_s(p, "No report");
		p = put_s(d, "Distance: "); if (r.local) put_s(p, "BASE"); else command_distance(p, r.pos.metres);
		p = put_s(e, "GPS report: "); if (r.local) put_s(p, origin ? "Base origin" : "No reference"); else if (r.has_pos) put_age_short(p, r.pos.age_ms); else put_s(p, "No report");
		if (r.has_pos && r.pos.age_ms > FARM_NBR_STALE_MS) put_s(e + strlen(e), " *");
		gfx_text_panel(8, 70, SAFE_W - 16, 132, C_CARD, (gfx_item_t[]){
			{ &f_med, 14, 74, command_status(&r), a },
			{ &f_small, 14, 103, C_TEXT, b },
			{ &f_small, 14, 125, C_TEXT, c },
			{ &f_small, 14, 147, C_CYAN, d },
			{ &f_small, 14, 169, r.has_pos && r.pos.age_ms > FARM_NBR_STALE_MS ? C_ORANGE : C_DIM, e }
		}, 5);
		command_footer(now);
		fv19_softkeys("Fleet", "Back");
		return;
	}
	gfx_text_panel(8, 68, SAFE_W - 16, 18, C_BG, (gfx_item_t[]){
		{ &f_tiny, 12, 69, C_DIM, "Radio" },
		{ &f_tiny, 52, 69, C_DIM, "Batt" },
		{ &f_tiny, 99, 69, C_DIM, "Distance" },
		{ &f_tiny, 169, 69, C_DIM, "Heard" }
	}, 4);
	for (int i = 0; i < FARM_FLEET_N; i++) {
		command_row_t r; command_row(i, origin, la, lo, now, &r);
		char id[5], bt[8], ds[16], ag[12];
		put_u(put_s(id, "R"), (uint32_t)(i + 1), 1, ' ');
		if (r.battery || r.local) put_s(put_u(bt, r.battery, 1, ' '), "%"); else put_s(bt, "--");
		if (r.local) put_s(ds, "BASE"); else command_distance(ds, r.pos.metres);
		int old = r.has_pos && r.pos.age_ms > FARM_NBR_STALE_MS && r.pos.metres != FARM_CMD_DIST_UNKNOWN;
		if (old) put_s(ds + strlen(ds), "*");
		if (r.local) put_s(ag, "Local");
		else if (!r.trusted) put_s(ag, "Blocked");
		else if (r.seen) put_age_short(ag, r.age);
		else put_s(ag, "--");
		int y = 86 + i * 24, ty = y + 4;
		color_t status = command_status(&r), bg = i == fv_cmd_sel ? FV_SEL : C_CARD;
		gfx_text_panel(8, y, SAFE_W - 16, 23, bg, (gfx_item_t[]){
			{ &f_small, 12, (int16_t)ty, status, id },
			{ &f_small, (int16_t)(82 - gfx_text_w(&f_small, bt)), (int16_t)ty, r.battery && r.battery < 20 ? C_ORANGE : C_TEXT, bt },
			{ &f_tiny, (int16_t)(154 - gfx_text_w(&f_tiny, ds)), (int16_t)(ty+2), old ? C_ORANGE : C_CYAN, ds },
			{ &f_tiny, (int16_t)(SAFE_W - 12 - gfx_text_w(&f_tiny, ag)), (int16_t)(ty+2), status, ag }
		}, 4);
	}
	command_footer(now);
	fv19_softkeys("Details", "Back");
}

// ---- 1.8-homestead19: Parked Relay / Base Relay ----
static void draw_parked(void)
{
	const farm_parked_t *pk = farm_parked_state();
	static const char *const mnames[4] = { "Off", "Ask (10s)", "Auto", "BASE (Perm)" };
	static const char *const pnames[3] = { "Low", "Mid", "High" };
	draw_header_box(pk->is_base ? "Base Relay" : "Parked Relay", "Up/Dn:Mode *:Pwr 6:Fix 7:Stuck");
	gfx_fill(8, 70, SAFE_W - 16, 198, C_CARD);

	char ln[44], *p;
	p = put_s(ln, "Mode: "); put_s(p, mnames[pk->mode < 4 ? pk->mode : 1]);
	gfx_text(&f_small, 14, 76, ln, pk->mode == FARM_PARK_BASE ? C_CYAN : C_TEXT, C_CARD);

	const char *st = pk->state == FARM_PARK_ST_ACTIVE ? (pk->is_base ? "ACTIVE: BASE RELAY" : "ACTIVE: PARKED RELAY")
	               : pk->state == FARM_PARK_ST_PROMPT ? "PROMPT: Become relay?" : "Idle";
	color_t sc = pk->state == FARM_PARK_ST_ACTIVE ? (pk->is_base ? C_CYAN : C_GREEN)
	           : pk->state == FARM_PARK_ST_PROMPT ? C_YELLOW : C_DIM;
	gfx_text(&f_small, 14, 100, st, sc, C_CARD);

	int eff_p = farm_parked_relay_power(1);
	p = put_s(ln, "Relay TX: "); p = put_s(p, pnames[pk->tx_pwr < 3 ? pk->tx_pwr : 1]);
	p = put_s(p, "  Duty: "); p = put_u(p, pk->duty_pct, 1, ' '); p = put_s(p, "%");
	if (pk->duty_drop_mid) { p = put_s(p, "->"); put_s(p, pnames[eff_p < 3 ? eff_p : 0]); }
	gfx_text(&f_tiny, 14, 126, ln, pk->duty_drop_mid ? C_ORANGE : C_CYAN, C_CARD);

	if (pk->is_base) {
		farm_mesh_info_t mi; farm_mesh_info(&mi);
		farm_vrelay_info_t vi; farm_vrelay_info(&vi);
		p = put_s(ln, "Relayed: D="); p = put_u(p, mi.relayed_cnt, 1, ' ');
		p = put_s(p, " V="); put_u(p, vi.relayed_cnt, 1, ' ');
		gfx_text(&f_tiny, 14, 146, ln, C_GREEN, C_CARD);
		// Compact last-heard per radio R1..R5
		uint32_t now = radio_farm_ms();
		p = put_s(ln, "Heard:");
		for (int i = 0; i < FARM_FLEET_N; i++) {
			const farm_nbr_t *nb = farm_nbr_entry(i);
			if (nb && (nb->flags & FARM_NBR_FLAG_VALID) && (now - nb->last_seen_ms) <= FARM_NBR_STALE_MS) {
				p = put_s(p, " R"); p = put_u(p, (uint32_t)(i + 1), 1, ' ');
			}
		}
		gfx_text(&f_tiny, 14, 166, ln, C_TEXT, C_CARD);
		{
			farm_bridge_info_t bi; farm_bridge_info(&bi);
			p = put_s(ln, "1:Bridge ");
			if (bi.on) { p = put_s(p, farm_ch_name[bi.vhf_idx]); p = put_s(p, "<->"); put_s(p, farm_ch_name[bi.uhf_idx]); }
			else put_s(p, "Off");
			gfx_text(&f_tiny, 14, 184, ln, bi.on ? C_GREEN : C_DIM, C_CARD);
			farm_wx_info_t wi; farm_wx_info(&wi);
			p = put_s(ln, "2:WX ");
			if (wi.on) {
				uint32_t hz = farm_noaa_hz[wi.ch_idx];
				p = put_u(p, hz / 1000000u, 1, ' '); *p++ = '.';
				p = put_u(p, (hz % 1000000u) / 1000u, 3, '0');
				p = put_s(p, " "); p = put_u(p, wi.iv_min, 1, ' '); put_s(p, "m (3:Ch)");
			} else put_s(p, "Off (1050Hz WAT)");
			gfx_text(&f_tiny, 14, 202, ln, wi.on ? C_CYAN : C_DIM, C_CARD);
		}
		if (pk->exit_confirm) {
			gfx_text(&f_small, 14, 220, "EXIT BASE? OK=Yes Back=No", C_RED, C_CARD);
		} else {
			gfx_text(&f_tiny, 14, 220, "Hold Back 1.5s to exit Base", C_YELLOW, C_CARD);
		}
	} else {
		p = put_s(ln, "Ext Pwr: "); p = put_s(p, pk->ext_pwr ? "INFERRED" : "Batt");
		if (pk->last_mv) { p = put_s(p, " ("); p = put_fix(p, pk->last_mv / 10, 2); put_s(p, "V)"); }
		gfx_text(&f_tiny, 14, 146, ln, pk->ext_pwr ? C_GREEN : C_DIM, C_CARD);

		p = put_s(ln, "GPS Stat: "); p = put_s(p, pk->stationary ? "YES (>=2m)" : gps.fix ? "Moving/Wait" : "No Fix");
		gfx_text(&f_tiny, 14, 166, ln, pk->stationary ? C_GREEN : C_DIM, C_CARD);

		if (pk->state == FARM_PARK_ST_PROMPT) {
			p = put_s(ln, "Auto-accept in "); p = put_u(p, (pk->prompt_rem_ms + 999u) / 1000u, 1, ' '); put_s(p, "s");
			gfx_text(&f_small, 14, 194, ln, C_YELLOW, C_CARD);
		} else if (fv_park_ovr) {
			gfx_text(&f_tiny, 14, 194, "Moving >5mph! OK again=Force", C_ORANGE, C_CARD);
		} else {
			gfx_text(&f_tiny, 14, 194, "OK: Manual Relay Post toggle", C_DIM, C_CARD);
			gfx_text(&f_tiny, 14, 212, "Auto-releases on move/unplug", C_DIM, C_CARD);
		}
	}
	{	// 1.8-homestead19d: base fixed position (6) and the stuck-PTT detector (7)
		const farm_wp_t *hw = farm_wp_get(0);
		int fx = farm_fixed_pos_on(), sk = farm_stuck_ptt_on();
		p = put_s(ln, "6:Fix "); p = put_s(p, fx ? "On" : "Off");
		if (fx && !(hw && hw->valid)) p = put_s(p, " noHome");
		p = put_s(p, "  7:Stuck "); put_s(p, sk ? "On" : "Off");
		gfx_text(&f_tiny, 14, 238, ln, fx ? C_CYAN : C_DIM, C_CARD);
	}
	if (pk->is_base)
		gfx_text_panel(8, 254, SAFE_W - 16, 18, C_CARD, (gfx_item_t[]){
			{ &f_tiny, 14, 256, C_CYAN, "5: Fleet Command Center" }
		}, 1);
	draw_softkeys(pk->exit_confirm ? "Exit" : "Toggle", "Back");
}

// ---- 1.8-homestead19: Rally Recall (WXV) ----
static void draw_rally(void)
{
	const farm_rally_t *rl = farm_rally_state();
	static const uint8_t cds[4] = { 0, 5, 10, 15 };
	static const char *const cd_lbl[4] = { "Off", "5 min", "10 min", "15 min" };
	static const char *const wp_lbl[7] = { "Home", "Bin", "Gate", "Eqpt", "Fence", "Pin 6", "GPS Pin" };

	if (rl->active && !rl->is_sender) {
		char ttl[28], *tp = put_s(ttl, "RALLY: "); put_s(tp, rl->label);
		draw_header_box(ttl, "Move to rally point");
		gfx_fill(8, 70, SAFE_W - 16, 198, C_CARD);
		char ln[40], *p;
		if (gps.fix) {
			p = put_s(ln, "Dist: "); p = put_u(p, rl->last_dist_m, 1, ' '); p = put_s(p, " m");
			gfx_text(&f_med, 14, 82, ln, rl->last_dist_m <= FARM_RALLY_ARRIVE_M ? C_GREEN : C_YELLOW, C_CARD);
			int dir16 = ((rl->last_brg_deg + 11) % 360) * 16 / 360;
			p = put_s(ln, "Bearing: "); p = put_u(p, (uint32_t)(rl->last_brg_deg < 0 ? 0 : rl->last_brg_deg), 1, ' ');
			p = put_s(p, " deg ("); p = put_s(p, farm_dir16[dir16 & 15]); put_s(p, ")");
			gfx_text(&f_small, 14, 120, ln, C_CYAN, C_CARD);
		} else {
			gfx_text(&f_small, 14, 96, "Waiting for GPS fix...", C_ORANGE, C_CARD);
		}
		if (rl->countdown_min) {
			uint32_t s = rl->rem_ms / 1000u;
			p = put_s(ln, "Countdown: "); p = put_u(p, s / 60u, 2, '0'); p = put_s(p, ":"); put_u(p, s % 60u, 2, '0');
			gfx_text(&f_small, 14, 152, ln, s < 60 ? C_RED : C_YELLOW, C_CARD);
		}
		const char *my_st = rl->arrived_sent ? "Status: ARRIVED (<30m)" : rl->moving_sent ? "Status: MOVING" : "Status: ACKed";
		gfx_text(&f_tiny, 14, 186, my_st, rl->arrived_sent ? C_GREEN : C_CYAN, C_CARD);
		gfx_text(&f_tiny, 14, 212, "Auto-sends Moving & Arrived", C_DIM, C_CARD);
		draw_softkeys("", "Back");
		return;
	}

	draw_header_box("Rally Recall", rl->active ? "#:Stand Down" : "Up/Dn:WP *:Timer OK:Send");
	gfx_fill(8, 70, SAFE_W - 16, 198, C_CARD);
	char ln[44], *p;
	if (!rl->active) {
		p = put_s(ln, "Point: "); put_s(p, wp_lbl[fv_ral_wp < 7 ? fv_ral_wp : 0]);
		gfx_text(&f_small, 14, 84, ln, C_CYAN, C_CARD);
		p = put_s(ln, "Timer: "); put_s(p, cd_lbl[fv_ral_cd < 4 ? fv_ral_cd : 0]);
		gfx_text(&f_small, 14, 114, ln, C_TEXT, C_CARD);
		int ok_wp = (fv_ral_wp < FARM_WP_N) ? farm_wp_get(fv_ral_wp)->valid : gps.fix;
		gfx_text(&f_tiny, 14, 146, ok_wp ? "Ready to transmit (3x AES)" : "No coords saved / No GPS",
		         ok_wp ? C_GREEN : C_ORANGE, C_CARD);
		gfx_text(&f_tiny, 14, 174, "Blocked in EMCON (radio silent)", C_DIM, C_CARD);
		gfx_text(&f_tiny, 14, 194, "Receivers auto-ACK & report", C_DIM, C_CARD);
		gfx_text(&f_tiny, 14, 212, "Moving / Arrived (<=30m)", C_DIM, C_CARD);
		(void)cds;
		draw_softkeys("Send Rally", "Back");
		return;
	}

	p = put_s(ln, "RALLY: "); put_s(p, rl->label);
	gfx_text(&f_small, 14, 78, ln, C_RED, C_CARD);
	if (rl->countdown_min) {
		uint32_t s = rl->rem_ms / 1000u;
		p = put_s(ln, "T-minus "); p = put_u(p, s / 60u, 2, '0'); p = put_s(p, ":"); put_u(p, s % 60u, 2, '0');
		gfx_text(&f_tiny, 14, 102, ln, C_YELLOW, C_CARD);
	}
	static const char *const blbl[4] = { "--", "ACK", "MOV", "ARR" };
	for (int i = 0; i < FARM_FLEET_N; i++) {
		int x = 14 + i * 43;
		uint8_t b = rl->board[i];
		color_t bg = b == FARM_RALLY_ARRIVED ? C_GREEN : b == FARM_RALLY_MOVING ? C_CYAN : b == FARM_RALLY_ACK ? C_YELLOW : C_BG;
		color_t fg = b ? C_BG : C_DIM;
		char tag[4] = { 'R', (char)('1' + i), 0, 0 };
		gfx_fill(x, 126, 38, 42, bg);
		gfx_text(&f_tiny, x + 10, 131, tag, fg, bg);
		gfx_text(&f_tiny, x + 6, 149, blbl[b < 4 ? b : 0], fg, bg);
	}
	gfx_text(&f_tiny, 14, 184, "Board: -- / ACK / MOV / ARR", C_DIM, C_CARD);
	gfx_text(&f_tiny, 14, 212, "Press # to send Stand Down", C_ORANGE, C_CARD);
	draw_softkeys("", "Back");
}

// ---- 1.8-homestead19: Stun / Wipe / Untrust + Stun Lock + Local Panic Zeroize ----
static void draw_sec(void)
{
	farm_sec_info_t si; farm_sec_info(&si);
	if (si.stun_active) {
		draw_header_box("RADIO STUNNED", "TX Disabled - Enter 4-digit PIN");
		gfx_fill(8, 76, SAFE_W - 16, 186, FV_DARKRED);
		gfx_text_c(&f_med, SAFE_W / 2, 98, "LOCKED", C_WHITE, FV_DARKRED);
		for (int i = 0; i < 4; i++) {
			gfx_round(56 + i * 30, 148, 18, 18, 9, i < fv_spin_cnt ? C_WHITE : C_SEP, FV_DARKRED);
		}
		gfx_text_c(&f_tiny, SAFE_W / 2, 198, "0-9: Enter PIN   Back: Del", C_YELLOW, FV_DARKRED);
		draw_softkeys("", "Del");
		return;
	}
	if (fv_panic_confirm) {
		draw_header_box("PANIC ZEROIZE", "Erase keys, pins & farm logs");
		gfx_fill(8, 76, SAFE_W - 16, 186, FV_DARKRED);
		gfx_text_c(&f_med, SAFE_W / 2, 108, "WIPE NOW?", C_WHITE, FV_DARKRED);
		gfx_text_c(&f_tiny, SAFE_W / 2, 150, "Clears AES keys & farm store.", C_YELLOW, FV_DARKRED);
		gfx_text_c(&f_tiny, SAFE_W / 2, 170, "Channels & firmware stay safe.", C_WHITE, FV_DARKRED);
		gfx_text_c(&f_small, SAFE_W / 2, 212, "OK = WIPE    Back = Cancel", C_WHITE, FV_DARKRED);
		draw_softkeys("WIPE", "Cancel");
		return;
	}
	if (fv_spin_edit) {
		draw_header_box("Stun Unlock PIN", fv_spin_edit == 1 ? "Enter new 4-digit PIN" : "Re-enter PIN to confirm");
		gfx_fill(8, 76, SAFE_W - 16, 186, C_CARD);
		for (int i = 0; i < 4; i++) {
			gfx_round(56 + i * 30, 138, 18, 18, 9, i < fv_spin_cnt ? C_CYAN : C_SEP, C_CARD);
		}
		gfx_text_c(&f_tiny, SAFE_W / 2, 188, "Stored hashed (never plaintext)", C_DIM, C_CARD);
		draw_softkeys("", "Cancel");
		return;
	}

	static const char *const anames[4] = { "STUN (PIN Lock)", "WIPE (Zeroize)", "UNTRUST (Block)", "RETRUST (Allow)" };
	static const char *const slbl[4] = { "Idle", "Sent...", "ACKed!", "Rejected" };
	int is_r1 = farm_sec_is_commander();
	draw_header_box("Stun / Wipe", is_r1 ? "Up/Dn:Tgt *:Act OK:Send" : "1:PIN 2:Cmdr 3:Accept");
	gfx_fill(8, 70, SAFE_W - 16, 198, C_CARD);

	char ln[44], *p;
	p = put_s(ln, "Target: R"); p = put_u(p, (uint32_t)(fv_sec_tgt + 1), 1, ' ');
	p = put_s(p, " ("); p = put_u(p, farm_fleet_slot_id(fv_sec_tgt < FARM_FLEET_N ? fv_sec_tgt : 1), 1, ' '); put_s(p, ")");
	gfx_text(&f_small, 14, 78, ln, C_CYAN, C_CARD);

	p = put_s(ln, "Action: "); put_s(p, anames[(fv_sec_act >= 1 && fv_sec_act <= 4) ? fv_sec_act - 1 : 0]);
	gfx_text(&f_small, 14, 104, ln, fv_sec_act == 2 ? C_RED : C_ORANGE, C_CARD);

	p = put_s(ln, "Status: "); put_s(p, slbl[si.last_status < 4 ? si.last_status : 0]);
	gfx_text(&f_tiny, 14, 132, ln, si.last_status == 2 ? C_GREEN : si.last_status == 3 ? C_RED : C_DIM, C_CARD);

	p = put_s(ln, "Untrusted:");
	if (!si.untrust_mask) put_s(p, " None");
	else {
		for (int i = 0; i < FARM_FLEET_N; i++)
			if (si.untrust_mask & (1u << i)) { p = put_s(p, " R"); p = put_u(p, (uint32_t)(i + 1), 1, ' '); }
	}
	gfx_text(&f_tiny, 14, 152, ln, si.untrust_mask ? C_RED : C_GREEN, C_CARD);

	p = put_s(ln, "Stun PIN: "); put_s(p, si.pin_set ? "Custom (hashed)" : "Default (1:Set)");
	gfx_text(&f_tiny, 14, 172, ln, C_DIM, C_CARD);

	if (fv_sec_confirm) {
		gfx_text(&f_small, 14, 200, "CONFIRM? OK=Send Back=No", C_RED, C_CARD);
	} else if (!is_r1) {
		gfx_text(&f_tiny, 14, 200, "Remote cmds: commander only", C_ORANGE, C_CARD);
		gfx_text(&f_tiny, 14, 220, "Hold # 3s: Local Panic Zeroize", C_DIM, C_CARD);
	} else {
		gfx_text(&f_tiny, 14, 200, "1:Set Stun PIN  Ctr:", C_DIM, C_CARD);
		char cs[12]; put_u(cs, si.tx_ctr, 1, ' ');
		gfx_text(&f_tiny, 150, 200, cs, C_CYAN, C_CARD);
		gfx_text(&f_tiny, 14, 220, "Hold # 3s: Local Panic Zeroize", C_DIM, C_CARD);
	}
	{
		int cs = farm_sec_get_commander_slot();
		char cl[44], *q = put_s(cl, "2:This radio commander: ");
		q = put_s(q, is_r1 ? "YES" : "no");
		gfx_text(&f_tiny, 14, 236, cl, is_r1 ? C_GREEN : C_DIM, C_CARD);
		q = put_s(cl, "3:Accept cmds from: ");
		if (cs < 0) put_s(q, "none");
		else { q = put_s(q, "R"); q = put_u(q, (uint32_t)(cs + 1), 1, ' '); q = put_s(q, " "); put_u(q, farm_sec_get_commander_id(), 1, ' '); }
		gfx_text(&f_tiny, 14, 250, cl, cs < 0 ? C_ORANGE : C_CYAN, C_CARD);
	}
	draw_softkeys(fv_sec_confirm ? "CONFIRM" : (is_r1 ? "Send" : "PIN"), "Back");
}

static void farm_draw_raw(void);
static void fv_live_redraw(void);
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
static void fv_category_sync_sig(void) { fv_live_sig=fv_dry_sig(); }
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
	case FV_MENU:        if(fv_cat==-2)draw_menu();else draw_category_menu(); break;
	case FV_LINK:        draw_link(); break;
	case FV_GEOFENCE:    draw_geofence(); break;
	case FV_PC_GEOFENCE: draw_pc_geofence(); break;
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
	case FV_MESH:        draw_mesh(); break;
	case FV_VRELAY:      draw_vrelay(); break;
	case FV_GODARK:      draw_godark(); break;
	case FV_REKEY:       draw_rekey(); break;
	case FV_REACH:       draw_reach(); break;
	case FV_PARKED:      draw_parked(); break;
	case FV_COMMAND:     draw_command(); break;
	case FV_RALLY:       draw_rally(); break;
	case FV_SEC:         draw_sec(); break;
	case FV_MISSED:      draw_missed(); break;
	case FV_FLEETCHECK:  draw_fleetcheck(); break;
	}
}

// ---- 1.8-homestead19e: Missed Calls ----

int farm_ui_missed_active(void) { return ui_is_app(A_FARM) && fv_mode == FV_MISSED; }

static void mc_name(const mc_t *e, char *out)
{
	contact_t c;
	if (e->kind == MC_FM) { strcpy(out, "FM activity"); return; }
	for (int i = 0; i < FARM_FLEET_N; i++)
		if (farm_fleet_slot_id(i) == e->src) { out[0] = 'R'; out[1] = (char)('1' + i); out[2] = 0; return; }
	if (contacts_find(e->src, &c) >= 0 && c.name[0]) {
		strncpy(out, c.name, 17); out[17] = 0; return;
	}
	put_u(out, e->src, 1, ' ');
}

void farm_ui_missed_badge(char *out)
{
	const mc_t *e = mc_get(0);
	out[0] = 0;
	if (!e) return;
	int n = mc_count();
	char nm[20]; mc_name(e, nm);
	char *p = put_s(out, "Missed");
	if (n > 1) { *p++ = ' '; p = put_u(p, (uint32_t)n, 1, ' '); }
	p = put_s(p, ": "); p = put_s(p, nm);
	p = put_s(p, " - ");
	uint32_t s = mc_age(e);
	if (s < 60) put_s(p, "now");
	else { p = put_u(p, s < 3600 ? s / 60 : s / 3600, 1, ' '); put_s(p, s < 3600 ? "m" : "h"); }
}

void farm_ui_open_missed(int from_home)
{
	if (from_home) open_app(A_FARM);
	fv_mode = FV_MISSED;
	fv_mc_home = (uint8_t)(from_home != 0);
	mc_select_newest();
	mc_view(1);
	farm_draw();
}

static void mc_sync_view(void)
{
	if (farm_ui_missed_active() && !fv_mc_dark) {
		if (mc_unseen()) mc_view(1);
		else mc_view_keep();
	} else mc_view(0);
}

static int mc_can_replay(const mc_t *e)
{
	farm_replay_info_t ri; farm_replay_info(&ri);
	return e && (e->flags & MC_REPLAY) && ri.count >= FARM_REPLAY_MIN_FRAMES && ri.caller_id == e->src;
}

// 1.8-homestead19e: composite header and soft keys when these lists repaint, without clearing under the text
static void fv19_header(const char *title, const char *sub)
{
	if (!ui_app_repainting() && !gfx_dry) gfx_fill(0, 0, SAFE_W, SAFE_H, C_BG);
	if (!gfx_dry) status_bar();
	// keep clear of the status bar above the title and of the separator below the subtitle
	gfx_item_t a = { &f_big, (int16_t)(SAFE_W / 2 - gfx_text_w(&f_big, title) / 2), 19, C_TEXT, title };
	gfx_item_t b = { &f_tiny, 10, 52, C_DIM, sub };
	gfx_text_panel(0, 22, SAFE_W, 19 + f_big.h - 22, C_BG, &a, 1);
	gfx_text_panel(0, 52, SAFE_W, f_tiny.h < 13 ? f_tiny.h : 13, C_BG, &b, 1);
	gfx_fill(0, 65, SAFE_W, 1, C_SEP);
}

static void fv19_softkeys(const char *l, const char *r)
{
	if (!ui_app_repainting() && !gfx_dry) { draw_softkeys(l, r); return; }
	gfx_item_t it[2] = {
		{ &f_small, 12, 291, C_TEXT, l },
		{ &f_small, (int16_t)(SAFE_W - 12 - gfx_text_w(&f_small, r)), 291, C_TEXT, r }
	};
	gfx_fill(0, 286, SAFE_W, 1, C_SEP);
	gfx_text_panel(0, 287, SAFE_W, 33, C_BG, it, 2);
}

static void draw_missed(void)
{
	int n = mc_count(), opts = farm_mc_opts();
	fv19_header("Missed Calls", n ? "PTT: talk back to selected" : "No missed calls");
	for (int i = 0; i < MC_N; i++) {
		int y = 69 + i * 34;
		const mc_t *e = mc_get(i);
		char l[48], t[32], d[64];
		color_t bg = C_BG, fg = C_TEXT, df = C_DIM;
		l[0] = t[0] = d[0] = 0;
		if (e) {
			int sel = i == mc_selected();
			bg = sel ? FV_SEL : C_CARD;
			fg = sel ? C_WHITE : C_TEXT;
			df = sel ? C_WHITE : C_DIM;
			mc_name(e, l);
			uint32_t s = mc_age(e);
			put_age_short(t, s * 1000u);
			uint32_t k = (uint32_t)strlen(t);
			strcpy(t + k, " ago");
			char *p = put_s(d, radio_mc_channel(e, 0));
			p = put_s(p, e->kind == MC_PRIVATE ? "  Private" : e->kind == MC_GROUP ? "  Group" :
			             e->kind == MC_FM ? "  FM" : "  Call me");
			if (e->clock != MC_NO_TIME) {
				p = put_s(p, "  ");
				put_hhmm(p, (uint8_t)(e->clock / 60), (uint8_t)(e->clock % 60));
			}
			if (mc_can_replay(e)) p = put_s(d + strlen(d), "  Play");
			int tw = gfx_text_w(&f_tiny, t);
			fit_dots(&f_small, l, SAFE_W - 40 - tw);
			fit_dots(&f_tiny, d, SAFE_W - 32);
			gfx_item_t it[3] = {
				{ &f_small, 14, (int16_t)(y + 1), fg, l },
				{ &f_tiny, (int16_t)(SAFE_W - 14 - tw), (int16_t)(y + 3), df, t },
				{ &f_tiny, 14, (int16_t)(y + 18), df, d }
			};
			gfx_text_panel(8, y, SAFE_W - 16, 32, bg, it, 3);
		} else gfx_fill(8, y, SAFE_W - 16, 32, C_BG);
	}
	gfx_text_panel(8, 240, SAFE_W - 16, 20, C_BG, (gfx_item_t[]){
		{ &f_tiny, 10, 244, C_TEXT, (opts & 4) ? "1: Wake screen on missed call  ON" : "1: Wake screen on missed call  OFF" } }, 1);
	gfx_text_panel(8, 262, SAFE_W - 16, 20, C_BG, (gfx_item_t[]){
		{ &f_tiny, 10, 265, C_DIM, (opts & 8) ? "2: FM activity ON     #: Clear all" : "2: FM activity OFF    #: Clear all" } }, 1);
	fv19_softkeys("OK: Replay", "Back");
}

static void missed_key(int k)
{
	const mc_t *e = mc_get(mc_selected());
	if (k == K_BACK) {
		if (farm_replay_playing()) { farm_replay_abort(); voice_stop(); }
		fv_mode = FV_MENU;
		mc_view(0);
		if (fv_mc_home) { farm_leave(); ui_open_home(); }
		else farm_draw();
		fv_mc_home = 0;
		return;
	}
	if (k == K_UP) mc_step(-1);
	else if (k == K_DOWN) mc_step(1);
	else if (k == K_HASH) {
		if (farm_replay_playing()) { farm_replay_abort(); voice_stop(); }
		mc_clear();
	} else if (k == K_OK) {
		if (farm_replay_playing()) { farm_replay_abort(); voice_stop(); }
		else if (!mc_can_replay(e)) ui_toast("Not stored");
		else if (rv.rx) ui_toast("Receiving: try again");
		else if (!farm_replay_start()) ui_toast("Not stored");
	} else if (k == K_1 || k == K_2) {
		int bit = k == K_1 ? 4 : 8;
		farm_mc_opts_set(farm_mc_opts() ^ bit);
	}
	fv_live_redraw();
}

// ---- 1.8-homestead19e: Fleet Check list ----
static void draw_fleetcheck(void)
{
	int on = !(farm_check_opts() & 0x20), n = fc_count();
	fv19_header("Fleet Check", on ? "On: rides on existing fleet data" : "Off");
	int top = fv_fc_sel >= 6 ? fv_fc_sel - 5 : 0;
	for (int row = 0; row < 6; row++) {
		int i = top + row, y = 70 + row * 28;
		const fc_entry_t *e = fc_get(i);
		char t[64] = "";
		color_t bg = e && i == fv_fc_sel ? FV_SEL : C_BG;
		color_t fg = e && i == fv_fc_sel ? C_WHITE : e && e->diff ? C_ORANGE : C_TEXT;
		if (e) fc_text(e, t);
		else if (!n && row == 0) strcpy(t, "No fleet reports yet");
		fit_dots(&f_small, t, SAFE_W - 32);
		gfx_text_panel(8, y, SAFE_W - 16, 26, bg, (gfx_item_t[]){ { &f_small, 14, (int16_t)(y + 3), fg, t } }, 1);
	}
	gfx_text_panel(8, 250, SAFE_W - 16, 22, C_BG, (gfx_item_t[]){
		{ &f_tiny, 10, 254, C_DIM, on ? "OK: turn Fleet Check Off" : "OK: turn Fleet Check On" } }, 1);
	fv19_softkeys(on ? "Turn Off" : "Turn On", "Back");
}
void farm_key(int k)
{
	if (fv_mode == FV_FLEETCHECK) {
		int n = fc_count();
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) {
			farm_check_toggle(0x20);
			if (farm_check_opts() & 0x20) fc_reset();
			fv_fc_sel = 0;
		} else if (k == K_UP && n) fv_fc_sel = (uint8_t)((fv_fc_sel + n - 1) % n);
		else if (k == K_DOWN && n) fv_fc_sel = (uint8_t)((fv_fc_sel + 1) % n);
		fv_live_redraw();
		return;
	}
	if (fv_mode == FV_MISSED) { missed_key(k); return; }
	if (fv_mode == FV_MENU) {
		if (fv_category_key(k)) return;
		if (k == K_BACK) { ui_leave_app(); return; }
		if (k == K_UP)   { fv_sel = (fv_sel + FV_MENU_N - 1) % FV_MENU_N; fv_live_redraw(); return; }
		if (k == K_DOWN) { fv_sel = (fv_sel + 1) % FV_MENU_N; fv_live_redraw(); return; }
		if (k == K_OK) {
			static const uint8_t map[FV_MENU_N] = {
				FV_REPLAY, FV_BATTERY, FV_GUARD, FV_RFI, FV_HOMING,
				FV_LINK, FV_GEOFENCE, FV_BREADCRUMBS, FV_DISTRESS,
				FV_WAYPOINTS, FV_DAYLIGHT, FV_ECHO, FV_NIGHT,
				FV_ACTIVITY, FV_WATCH, FV_COV, FV_FIND_PICK, FV_STAT_PICK,
				FV_MOVE, FV_SPEED, FV_RANGE, FV_EMCON, FV_ROT, FV_DF, FV_DURESS_PIN,
				FV_MESH, FV_VRELAY, FV_GODARK, FV_REKEY,
				FV_REACH, FV_PARKED, FV_RALLY, FV_SEC, FV_MISSED, FV_MENU, FV_FLEETCHECK
			};
			if (fv_sel == 34) {
				farm_check_toggle(0x10);
				gps_check_enable(!(farm_check_opts() & 0x10));
				if(fv_cat==1)fv_category_refresh();else fv_live_redraw();
				return;
			}
			if (fv_sel == 35) fv_fc_sel = 0;
			fv_mode = map[fv_sel];
			fv_distress_hold_ms = 0;
			if (fv_mode == FV_PARKED && farm_parked_is_base()) { base_relay_open(); return; }
			if (fv_mode == FV_MISSED) { farm_ui_open_missed(0); return; }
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

	if (fv_mode == FV_PC_GEOFENCE) {
		if(k==K_BACK){fv_mode=FV_GEOFENCE;farm_draw();}
		else if(k==K_OK){pg_pause(!pg_paused());farm_draw();}
		return;
	}
	if (fv_mode == FV_GEOFENCE) {
		if(k==K_1){fv_mode=FV_PC_GEOFENCE;farm_draw();return;}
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

	if (fv_mode == FV_MESH) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) { farm_mesh_set_on(!farm_mesh_is_on()); farm_draw(); return; }
		if (k == K_UP) {
			uint8_t h = farm_mesh_get_hops();
			farm_mesh_set_hops(h < 4 ? (uint8_t)(h + 1) : 1);
			farm_draw(); return;
		}
		if (k == K_DOWN) {
			uint8_t h = farm_mesh_get_hops();
			farm_mesh_set_hops(h > 1 ? (uint8_t)(h - 1) : 4);
			farm_draw(); return;
		}
		return;
	}

	if (fv_mode == FV_VRELAY) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) { farm_vrelay_set_on(!farm_vrelay_is_on()); farm_draw(); return; }
		return;
	}

	if (fv_mode == FV_GODARK) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) {
			if (radio_farm_start_godark(0, 0)) toast_c("GO DARK sent (3x)", C_ORANGE);
			else ui_toast("Need DMR channel");
			farm_draw(); return;
		}
		if (k == K_STAR) {
			if (radio_farm_start_godark(0, 1)) toast_c("SILENT GO DARK sent", C_RED);
			else ui_toast("Need DMR channel");
			farm_draw(); return;
		}
		if (k == K_HASH) {
			if (radio_farm_start_godark(1, 0)) toast_c("GO LIGHT sent (3x)", C_GREEN);
			else ui_toast("Need DMR channel");
			farm_draw(); return;
		}
		if (k == K_UP || k == K_DOWN) {
			static const uint8_t pres[4][3] = { {0, 21, 5}, {1, 21, 5}, {1, 22, 6}, {1, 20, 6} };
			uint8_t on = 0, sh = 21, eh = 5;
			farm_dark_sched_get(&on, &sh, &eh);
			int ci = 0;
			for (int i = 0; i < 4; i++) if (pres[i][0] == on && pres[i][1] == sh && pres[i][2] == eh) { ci = i; break; }
			int ni = (ci + (k == K_UP ? 1 : 3)) % 4;
			farm_dark_sched_set(pres[ni][0], pres[ni][1], pres[ni][2]);
			farm_draw(); return;
		}
		return;
	}

	if (fv_mode == FV_REKEY) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_UP || k == K_DOWN) {
			static const uint16_t dp[5] = { 0, 7, 14, 30, 90 };
			uint16_t cur = farm_key_rot_get(); int ci = 0;
			for (int i = 0; i < 5; i++) if (dp[i] == cur) { ci = i; break; }
			int ni = (ci + (k == K_UP ? 1 : 4)) % 5;
			uint64_t utc_s = (gps.have_time && gps.tod_ok) ? farm_utc_epoch_s(2000 + gps.year, gps.month, gps.day, gps.hour, gps.minute, gps.second) : 0;
			farm_key_rot_set(dp[ni], (uint32_t)(utc_s / 86400u));
			farm_draw(); return;
		}
		if (k == K_HASH) {
			radio_farm_abort_rekey();
			toast_c("OTA Rekey aborted", C_ORANGE);
			farm_draw(); return;
		}
		if (k == K_OK) {
			farm_rekey_info_t rk; farm_rekey_info(&rk, 0, 0);
			uint8_t next_slot = (uint8_t)((rk.active_slot + 1u) % FARM_KEY_SLOTS);
			uint8_t next_kid = (uint8_t)(next_slot + 1u);
			if (radio_farm_start_rekey(0x1Fu, next_slot, next_kid)) toast_c("OTA Rekey started", C_CYAN);
			else ui_toast("Need DMR channel (non-EMCON)");
			farm_draw(); return;
		}
		return;
	}


	if (fv_mode == FV_REACH) {
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (k == K_OK) {
			if (radio_farm_send_nbr_beacon()) toast_c("Neighbor beacon sent", C_CYAN);
			else ui_toast("Need DMR channel (non-EMCON)");
			farm_draw(); return;
		}
		return;
	}

	if (fv_mode == FV_COMMAND) {
		if (k == K_P2 || k == K_5 || !farm_parked_is_base()) { fv_mode = FV_PARKED; fv_cmd_detail = 0; farm_draw(); return; }
		if (k == K_P1) { if (fv_cmd_detail) { fv_cmd_detail = 0; farm_draw(); } return; }
		if (k == K_BACK) {
			if (fv_cmd_detail) fv_cmd_detail = 0;
			else fv_mode = FV_PARKED;	// 1.8-homestead5: short Back returns to the Base Relay screen
			farm_draw(); return;
		}
		if (k == K_OK) { fv_cmd_detail = !fv_cmd_detail; farm_draw(); return; }
		if (k == K_UP || k == K_DOWN) {
			fv_cmd_sel = (uint8_t)((fv_cmd_sel + FARM_FLEET_N + (k == K_UP ? -1 : 1)) % FARM_FLEET_N);
			fv_live_redraw(); return;
		}
		if (k == K_4) { fv_cmd_wx_pending = 0; fv_live_redraw(); return; } // display acknowledgement only
		return;
	}

	if (fv_mode == FV_PARKED) {
		const farm_parked_t *pk = farm_parked_state();
		if (pk->exit_confirm) {
			int bcn = 0;
			if (k == K_OK) {
				farm_parked_base_exit_confirm(1, &bcn);
				if (bcn) radio_farm_send_nbr_beacon();
				toast_c("Exited Base Relay", C_ORANGE);
				farm_draw(); return;
			}
			if (k == K_BACK) {
				farm_parked_base_exit_confirm(0, 0);
				farm_draw(); return;
			}
			return;
		}
		if (pk->is_base && (k == K_P1 || k == K_5)) { command_open(); return; }
		if (k == K_BACK) {
			if (pk->state == FARM_PARK_ST_PROMPT) { farm_parked_prompt_answer(0, 0); farm_draw(); return; }
			fv_park_ovr = 0;
			fv_mode = FV_MENU; farm_draw(); return;
		}
		if (k == K_UP || k == K_DOWN) {
			uint8_t m = farm_parked_get_mode();
			m = (uint8_t)((m + (k == K_UP ? 3u : 1u)) % 4u);
			farm_parked_set_mode(m);
			if (m == FARM_PARK_BASE) { radio_farm_send_nbr_beacon(); base_relay_open(); return; }
			farm_draw(); return;
		}
		if (k == K_STAR) {
			uint8_t p = (uint8_t)((farm_parked_get_tx_pwr() + 1u) % 3u);
			farm_parked_set_tx_pwr(p);
			farm_draw(); return;
		}
		if (k == K_1) {
			int on = farm_bridge_is_on();
			uint8_t vi = farm_bridge_vhf_idx(), ui = farm_bridge_uhf_idx();
			if (!on) farm_bridge_set(1, 0, 2);
			else if (vi == 0 && ui == 2) farm_bridge_set(1, 0, 3);
			else if (vi == 0 && ui == 3) farm_bridge_set(1, 1, 2);
			else if (vi == 1 && ui == 2) farm_bridge_set(1, 1, 3);
			else farm_bridge_set(0, 0, 2);
			farm_draw(); return;
		}
		if (k == K_2) {
			farm_wx_set(!farm_wx_is_on(), farm_wx_ch_idx(), farm_wx_iv_min());
			farm_draw(); return;
		}
		if (k == K_3) {
			farm_wx_set(farm_wx_is_on(), (uint8_t)((farm_wx_ch_idx() + 1u) % FARM_NOAA_N), farm_wx_iv_min());
			farm_draw(); return;
		}
		if (k == K_6) {	// 1.8-homestead19d
			farm_fixed_pos_set(!farm_fixed_pos_on());
			farm_draw(); return;
		}
		if (k == K_7) {	// 1.8-homestead19d
			farm_stuck_ptt_set(!farm_stuck_ptt_on());
			farm_draw(); return;
		}
		if (k == K_OK) {
			int bcn = 0;
			if (pk->state == FARM_PARK_ST_PROMPT) {
				farm_parked_prompt_answer(1, &bcn);
				if (bcn) radio_farm_send_nbr_beacon();
				toast_c("Parked Relay ON", C_GREEN);
				farm_draw(); return;
			}
			if (pk->is_base) {
				farm_parked_base_exit_request();
				farm_draw(); return;
			}
			uint8_t mph = (gps.fix && gps.speed_kmh10 > 0) ? (uint8_t)((gps.speed_kmh10 * 10u) / 161u) : 0u;
			int r = farm_parked_manual_toggle(gps.fix, mph, fv_park_ovr, &bcn);
			if (r < 0) {
				fv_park_ovr = 1;
				ui_toast("Moving >5mph: OK again to force");
			} else {
				fv_park_ovr = 0;
				if (bcn) radio_farm_send_nbr_beacon();
				toast_c(r ? "Relay Post ON" : "Relay Post OFF", r ? C_GREEN : C_ORANGE);
			}
			farm_draw(); return;
		}
		return;
	}

	if (fv_mode == FV_RALLY) {
		const farm_rally_t *rl = farm_rally_state();
		if (k == K_BACK) { fv_mode = FV_MENU; farm_draw(); return; }
		if (rl->active) {
			if (rl->is_sender && k == K_HASH) {
				radio_farm_rally_stand_down();
				toast_c("Stand Down sent", C_ORANGE);
				farm_draw(); return;
			}
			return;
		}
		if (k == K_UP || k == K_DOWN) {
			fv_ral_wp = (uint8_t)((fv_ral_wp + (k == K_UP ? 6u : 1u)) % 7u);
			farm_draw(); return;
		}
		if (k == K_STAR) {
			fv_ral_cd = (uint8_t)((fv_ral_cd + 1u) % 4u);
			farm_draw(); return;
		}
		if (k == K_OK) {
			static const uint8_t cds[4] = { 0, 5, 10, 15 };
			if (radio_farm_start_rally(fv_ral_wp, cds[fv_ral_cd & 3])) toast_c("RALLY RECALL SENT", C_RED);
			else ui_toast("Need valid WP/GPS & DMR (non-EMCON)");
			farm_draw(); return;
		}
		return;
	}

	if (fv_mode == FV_SEC) {
		if (farm_sec_is_stunned()) {
			if (k == K_BACK && fv_spin_cnt > 0) { fv_spin_cnt--; farm_draw(); return; }
			if (k >= K_0 && k <= K_9 && fv_spin_cnt < 4) {
				fv_spin_buf[fv_spin_cnt++] = (char)('0' + (k - K_0));
				if (fv_spin_cnt == 4) {
					fv_spin_buf[4] = 0; fv_spin_cnt = 0;
					if (farm_sec_unlock_pin(fv_spin_buf)) {
						toast_c("Radio UNLOCKED", C_GREEN);
					} else {
						toast_c("Wrong PIN", C_RED);
					}
				}
				farm_draw(); return;
			}
			return;
		}
		if (fv_panic_confirm) {
			if (k == K_OK) {
				fv_panic_confirm = 0;
				radio_farm_panic_wipe();
				toast_c("ZEROIZED", C_RED);
				farm_draw(); return;
			}
			if (k == K_BACK) { fv_panic_confirm = 0; farm_draw(); return; }
			return;
		}
		if (fv_spin_edit) {
			if (k == K_BACK) {
				if (fv_spin_cnt > 0) fv_spin_cnt--;
				else fv_spin_edit = 0;
				farm_draw(); return;
			}
			if (k >= K_0 && k <= K_9 && fv_spin_cnt < 4) {
				fv_spin_buf[fv_spin_cnt++] = (char)('0' + (k - K_0));
				if (fv_spin_cnt == 4) {
					fv_spin_buf[4] = 0; fv_spin_cnt = 0;
					if (fv_spin_edit == 1) {
						memcpy(fv_spin_first, fv_spin_buf, 5);
						fv_spin_edit = 2;
					} else {
						if (!memcmp(fv_spin_first, fv_spin_buf, 4)) {
							farm_sec_set_pin(fv_spin_buf);
							fv_spin_edit = 0;
							toast_c("Stun PIN saved (hashed)", C_GREEN);
						} else {
							fv_spin_edit = 1;
							ui_toast("PIN mismatch: try again");
						}
					}
				}
				farm_draw(); return;
			}
			return;
		}
		if (k == K_BACK) {
			if (fv_sec_confirm) { fv_sec_confirm = 0; farm_draw(); return; }
			fv_mode = FV_MENU; farm_draw(); return;
		}
		if (k == K_1) {
			fv_spin_edit = 1; fv_spin_cnt = 0; fv_sec_confirm = 0;
			farm_draw(); return;
		}
		if (k == K_2) {	// Homestead: mark this radio as the commander
			farm_sec_set_commander(!farm_sec_is_commander());
			fv_sec_confirm = 0;
			farm_draw(); return;
		}
		if (k == K_3) {	// Homestead: choose which Private Call contact (R1..R5) is the commander
			int cs = farm_sec_get_commander_slot(), pc = farm_fleet_private_count();
			if (pc > FARM_FLEET_N) pc = FARM_FLEET_N;
			cs = cs + 1;
			if (cs >= pc) cs = -1;
			farm_sec_set_commander_slot(cs);
			fv_sec_confirm = 0;
			farm_draw(); return;
		}
		if (k == K_UP || k == K_DOWN) {
			// Target R2..R5 (indices 1..4)
			fv_sec_tgt = (uint8_t)(1u + ((fv_sec_tgt - 1u + (k == K_UP ? 3u : 1u)) % 4u));
			fv_sec_confirm = 0;
			farm_draw(); return;
		}
		if (k == K_STAR) {
			fv_sec_act = (uint8_t)(1u + (fv_sec_act % 4u));
			fv_sec_confirm = 0;
			farm_draw(); return;
		}
		if (k == K_OK) {
			if (!farm_sec_is_commander()) {
				ui_toast("Remote cmd: commander only");
				farm_draw(); return;
			}
			if (!fv_sec_confirm) {
				fv_sec_confirm = 1;
				farm_draw(); return;
			}
			fv_sec_confirm = 0;
			uint32_t tid = farm_fleet_slot_id(fv_sec_tgt < FARM_FLEET_N ? fv_sec_tgt : 1);
			if (radio_farm_send_sec_cmd(tid, fv_sec_act)) toast_c("Security cmd sent", C_ORANGE);
			else ui_toast("Send failed (need DMR/AES)");
			farm_draw(); return;
		}
		return;
	}
}

int farm_ui_key_intercept(int k)
{
	int handled = 0;
	if (farm_sec_is_stunned()) {
		if (!ui_is_app(A_FARM) || fv_mode != FV_SEC) {
			fv_mode = FV_SEC;
			ui_enter_app_view(A_FARM);
		}
		farm_key(k);
		return 1;
	}
	if (fv_panic_confirm) {
		if (!ui_is_app(A_FARM) || fv_mode != FV_SEC) {
			fv_mode = FV_SEC;
			ui_enter_app_view(A_FARM);
		}
		farm_key(k);
		return 1;
	}
	if (farm_parked_is_locked()) {
		farm_parked_wake_screen();
		backlight(1);
		return 1;
	}
	if (farm_parked_is_prompting() && !ui_is_app(A_FARM)) {
		int bcn = 0;
		if (k == K_OK) { farm_parked_prompt_answer(1, &bcn); if (bcn) radio_farm_send_nbr_beacon(); toast_c("Parked Relay ON", C_GREEN); return 1; }
		if (k == K_BACK) { farm_parked_prompt_answer(0, 0); ui_toast("Relay declined"); return 1; }
	}
	if (farm_rally_state()->alert_active) {
		farm_rally_dismiss_alert();
		fv_mode = FV_RALLY;
		ui_enter_app_view(A_FARM);
		farm_draw();
		return 1;
	}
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

void farm_ui_missed_lit(int lit) { fv_mc_dark = (uint8_t)!lit; }
int farm_ui_missed_is_dark(void) { return fv_mc_dark; }

void farm_ui_tick(uint32_t ms, int raw_key)
{
	pg_tick(ms,gps_zone_seq,gps_zone_good(),gps.lat_e5,gps.lon_e5,gps_error_m(),radio_dmr_id_now());
	mc_sync_view();
	int base = farm_parked_is_base();
	if (!base) {
		fv_cmd_shown = 0;
		if (ui_is_app(A_FARM) && fv_mode == FV_COMMAND) { fv_mode = FV_PARKED; farm_draw(); }
	} else {
		farm_wx_info_t wi; farm_wx_info(&wi);
		if (wi.alerts_sent && wi.alerts_sent != fv_cmd_wx_seen)
			command_wx_note(farm_noaa_hz[wi.ch_idx < FARM_NOAA_N ? wi.ch_idx : 6]);
		fv_cmd_wx_seen = wi.alerts_sent;
		if (!fv_cmd_shown && ui_screen_current() == S_HOME && !rv.tx &&
		    !farm_emcon_is_on() && !farm_sec_is_stunned()) {
			ui_enter_app_view(A_FARM);
			base_relay_open();
		}
	}
	int wx_on = radio_wx_alert();
	if (wx_on && !fv_cmd_wx_radio_was) command_wx_note(radio_wx_alert_hz());
	fv_cmd_wx_radio_was = (uint8_t)(wx_on != 0);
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
		if (gps.have_time && gps.tod_ok) {
			int tot_m = (int)gps.hour * 60 + (int)gps.minute + current_tz_offset_min();
			while (tot_m < 0) tot_m += 1440;
			while (tot_m >= 1440) tot_m -= 1440;
			farm_dark_sched_tick(1, tot_m / 60);
		}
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

	// 5c. 1.8-homestead19: Local Panic Zeroize (hold # 3 s), Parked/Base hold-Back exit, Rally alert tone
	if (raw_key == K_HASH && !farm_sec_is_stunned() && !fv_panic_confirm) {
		if ((fv_panic_hold_ms += ms) >= 3000u) {
			fv_panic_hold_ms = 0;
			fv_panic_confirm = 1;
			fv_mode = FV_SEC;
			if (!ui_is_app(A_FARM)) ui_enter_app_view(A_FARM);
			else farm_draw();
			beep_tone(1800, 120); beep_done();
		}
	} else if (raw_key != K_HASH) {
		fv_panic_hold_ms = 0;
	}
	if (raw_key == K_BACK && farm_parked_is_active()) {
		if ((fv_park_back_ms += ms) >= 1500u) {
			fv_park_back_ms = 0;
			if (farm_parked_is_base()) {
				farm_parked_base_exit_request();
				fv_mode = FV_PARKED;
				if (!ui_is_app(A_FARM)) ui_enter_app_view(A_FARM);
				else farm_draw();
			} else {
				int bcn = 0;
				farm_parked_exit(&bcn);
				backlight(1);
				if (bcn) radio_farm_send_nbr_beacon();
				toast_c("Parked Relay OFF", C_ORANGE);
			}
		}
	} else if (raw_key != K_BACK) {
		fv_park_back_ms = 0;
	}

	{
		uint32_t wsrc = 0; uint8_t wch = 6;
		if (farm_wx_take_rx_alert(&wsrc, &wch)) {
			command_wx_note(farm_noaa_hz[wch < FARM_NOAA_N ? wch : 6]);
			beep_tone(1050, 220); beep_tone(1500, 180); beep_done();
			uint32_t hz = farm_noaa_hz[wch < FARM_NOAA_N ? wch : 6];
			char w[64], *p = put_s(w, "NOAA WX ALERT (");
			p = put_u(p, hz / 1000000u, 1, ' '); *p++ = '.';
			p = put_u(p, (hz % 1000000u) / 1000u, 3, '0'); put_s(p, ")");
			toast_c(w, C_RED);
			ui_overlay_hold(4500);
		}
	}
	if(!rv.tx&&!rv.rx&&!rv.scan&&!farm_emcon_is_on()&&!farm_sec_is_stunned()&&!farm_parked_is_locked()&&!ui_overlay_visible()&&ui_screen_current()!=S_PIN&&!farm_distress_rx_active(0,0,0)){
		int z,arr;if(pg_take(&z,&arr)){char name[13],w[36];if(pg_name(z,name)){char *p=put_s(w,arr?"Entered: ":"Left: ");put_s(p,name);farm_soft_chime(arr?1400:950,arr?1850:750);toast_c(w,arr?C_GREEN:C_ORANGE);ui_overlay_hold(3500);}}
	}
	// 6. Live screen refreshes (Find Radio, Link Check, Distress countdown, Waypoint Guide, homestead14 views)
	if (ui_is_app(A_FARM)) {
		fv_category_refresh(); // Only the visible generic category status may have changed.
		if (fv_mode == FV_FIND_LIVE) {
			int hz = 0;
			if (farm_find_take_pulse_beep(&hz)) {
				if (!fv_find_mute && !rv.tx && !rv.rx) { beep_tone((uint32_t)hz, 75); beep_done(); }
				farm_draw();
				fv_live_ms = 0;
			} else if ((fv_live_ms += ms) >= 500u) { fv_live_ms = 0; fv_live_redraw(); }
		} else if (fv_mode == FV_PC_GEOFENCE || fv_mode == FV_LINK || fv_mode == FV_DISTRESS || fv_mode == FV_WP_GUIDE || fv_mode == FV_REPLAY || fv_mode == FV_BATTERY || fv_mode == FV_RFI || fv_mode == FV_HOMING || fv_mode == FV_MOVE || fv_mode == FV_SPEED || fv_mode == FV_RANGE || fv_mode == FV_ROT || fv_mode == FV_DF || fv_mode == FV_MESH || fv_mode == FV_VRELAY || fv_mode == FV_GODARK || fv_mode == FV_REKEY || fv_mode == FV_REACH || fv_mode == FV_PARKED || fv_mode == FV_COMMAND || fv_mode == FV_RALLY || fv_mode == FV_SEC || fv_mode == FV_MISSED || fv_mode == FV_FLEETCHECK) {
			if ((fv_live_ms += ms) >= 500u) { fv_live_ms = 0; fv_live_redraw(); }
		}
	}
}
