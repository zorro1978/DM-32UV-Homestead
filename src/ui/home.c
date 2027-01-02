// SPDX-License-Identifier: GPL-3.0-or-later
#include "home.h"
#include "missed.h"
#include "farm_view.h"
#include "analog.h"
#include "aprs.h"
#include "board.h"
#include "c7000.h"
#include "chans.h"
#include "chmode.h"
#include "chrome.h"
#include "codec.h"
#include "crypt.h"
#include "dmr.h"
#include "dpmr.h"
#include "draw.h"
#include "dstar.h"
#include "fonts.h"
#include "format.h"
#include "geo.h"
#include "gps.h"
#include "icons.h"
#include "m17.h"
#include "mini.h"
#include "overlay.h"
#include "nxdn.h"
#include "p25.h"
#include "preferences.h"
#include "radio.h"
#include "rf.h"
#include "settings.h"
#include "t3.h"
#include "ui.h"
#include "voice.h"
#include "ysf.h"

// field build 5: one line buffer in RAM shared by the home screen and the menu, not on the stack
color_t ui_line[SAFE_W];

// ---- pills: home_pills (1.1.3: the row fits itself to the card) ----

// ---- home ----
// field build 2: OEM Baofeng DM-32UV style dual standby. Two full-width bands (A on top, B below) on the plain
// background, split by a thin divider, an active-side bar on the left edge, a compact S-meter and status line under
// band B, and a softkey bar at the bottom (Menu | ENC | A/B). No rounded cards, no bubble pills, no GPS card.
#define CHIP_Y	246			// (old layout; only the unused pill_at refers to it)

static int home_full;
static int home_typing;	// digits being typed
static const ui_home_entry_t *home_ent;
int side_b_now(void);
static int other_shown(void) { return rv.dual == 2 && !rv.tx; }
// the side on the receiver now: the side in use, or the other one while dual watch hears it (or PTT B talks on it)
static __attribute__((noinline)) int rx_side_b(void) { return side_b_now() ^ (other_shown() || (rv.tx && radio_on_b())); }
// the zone of the side not in use (saved by the * swap; before the first swap it is the dual watch channel, GMRS in WaveX)
// 1.8-homestead19d (upstream PR #310, issue #309): the zone of the side on the card that is not on the receiver (rv.b_zone,
// filled by side_view). It was always the saved other side's: while dual watch had side B on the receiver, the lower card
// showed side A's channel under side B's zone. Before the first * swap there is no saved other side: zone 1, as before
const char *home_other_zone(void)
{
	if (saved.x[140] != 0xB1) return zone_name(0);
	return rv.b_zone == RV_VFO ? "VFO" : zone_name(rv.b_zone);
}
static int other_sq_now(void) { unsigned v = (saved.x[150] >> 1) & 15; return v >= 1 && v <= 10 ? (int)v - 1 : ui_setting(SET_SQ)->v; }


// ---- field build 4: the stock Baofeng DM-32UV (L01.048) home screen ----
// Status bar (GPS pin, DW, battery) over a thin white line; two bands, each: top row (red triangle on the active band,
// power H/M/L, bandwidth N/W, encryption shield, DIG / ANA badge), centred channel name, centred frequency, zone name
// (green on A, blue on B) and "CH n", and the meter row (orange A/B square and the outlined tick bar). Softkeys Menu | A/B.
// Every part is composed row by row in RAM and written once (field build 3 engine: no clear before a redraw, issue #74).
#define ST_LINE	22
#define BA_Y	24
#define BAND_H	117
#define BB_Y	143
#define SK_Y	284


typedef struct {
	int y, sb, active, onrx, heard, tx, tx_other, rx, mode, wide, power, chno, vfo_here, typing, enc, level, digital;
	const ui_home_entry_t *entry;
	char z[40], n[64], fq[24], call[64];
	int nokey;			// 1.8-homestead9: live DMR call encrypted without our key
	int auto_pow;			// 1.8-homestead: Link-Margin Auto-Power actively driving TX power
	int emerg;			// 1.8-homestead9: live DMR call with the emergency bit
	uint8_t where_len;		// 1.8-homestead: length of trailing " X.Xmi NW" suffix in call[]
} band_t;

static int mic_seg = -1;
static band_t prev_band[2]; static uint8_t band_valid[2];	// field build 6: what each band showed last
static void other_side(int *vfo, int *z, int *i)
{
	if (saved.x[140] == 0xB1) { *vfo = saved.x[141]; *z = saved.x[142]; *i = saved.x[143] | saved.x[144] << 8; }
	else { *vfo = 0; *z = 0; *i = saved.b_idx < 40 ? saved.b_idx : 11; }
	if (!*vfo && (*z >= zone_count() || *i >= zone_len(*z))) { *z = 0; *i = 0; }
}

static void px_rect(color_t *row, int x0, int x1, color_t c) { for (int k = x0; k < x1; k++) if (k >= 0 && k < SAFE_W) row[k] = c; }

// a small shield, 13 wide x 16 high, centred at cx
static void shield_px(color_t *row, int cx, int r, int rr)
{
	if (rr < 0 || rr >= 16) return;
	static const uint8_t hw[16] = { 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 5, 5, 4, 3, 2, 1 };
	int w = hw[rr], x0 = cx - w, x1 = cx + w;
	color_t edge = C_WHITE, in = rr < 8 ? RGB(40, 110, 230) : RGB(210, 40, 40);
	for (int k = x0; k < x1; k++) row[k] = (k < x0 + 1 || k >= x1 - 1 || rr == 0) ? edge : in;
	if (rr >= 14) px_rect(row, cx - 1, cx + 1, edge);
	// a white check
	if (rr >= 5 && rr <= 10) {
		int cxk = rr <= 8 ? cx - 3 + (rr - 5) : cx + (rr - 8);
		if (rr <= 8) { row[cx - 3 + (rr - 5)] = C_WHITE; }
		else row[cxk] = C_WHITE;
		if (rr == 8) row[cx] = C_WHITE;
	}
	(void)r;
}

// 1.8-homestead: fit text into maxw with optional trailing suffix (e.g. " 1.4mi NW") preserved when truncating name
static void fit_keep_suffix(const font_t *f, char *s, int where_len, int maxw)
{
	if (gfx_text_w(f, s) <= maxw) return;
	int len = (int)strlen(s);
	if (where_len > 0 && where_len < len) {
		char suf[20];
		int sl = where_len < (int)sizeof suf - 1 ? where_len : (int)sizeof suf - 1;
		memcpy(suf, s + len - where_len, (size_t)sl); suf[sl] = 0;
		int sw = gfx_text_w(f, suf);
		if (sw + 18 <= maxw) {
			s[len - where_len] = 0;
			fit_dots(f, s, maxw - sw);
			int nl = (int)strlen(s);
			if (nl + sl < 47) { memcpy(s + nl, suf, (size_t)sl); s[nl + sl] = 0; }
			return;
		}
	}
	fit_dots(f, s, maxw);
}

static void badge(color_t *row, int x0, int x1, int rr, int h, color_t c)
{
	if (rr < 0 || rr >= h) return;
	int e = rr < 2 ? 2 - rr : rr >= h - 2 ? rr - (h - 3) : 0;
	px_rect(row, x0 + e, x1 - e, c);
}

static void band_draw(const band_t *b, int r0, int r1)
{
	char nk[64];	// 1.8-homestead9: "NO KEY" + caller, shortened to fit (must outlive the row loop)
	const int W = SAFE_W, y = b->y;
	color_t *row = ui_line;
	const font_t *nf = &f_big;
	int namew = gfx_text_w(nf, b->n);
	if (namew > 200) { nf = &f_med; namew = gfx_text_w(nf, b->n); }
	if (namew > 200) { nf = &f_small; namew = gfx_text_w(nf, b->n); }
	const font_t *ff = &f_med;
	if (gfx_text_w(ff, b->fq) > 200) ff = &f_small;
	static const char pw[] = "LMH";
	static const color_t pwc[3] = { RGB(40, 210, 60), RGB(245, 210, 40), RGB(240, 60, 40) };	// 1.8-homestead: L green, M yellow, H red
	char pl[2] = { pw[b->power % 3], 0 }, bw[2] = { b->wide ? 'W' : 'N', 0 };
	char ch[12] = "";
	if (b->vfo_here) strcpy(ch, "VFO");
	else { char *p = put_s(ch, "CH "); put_u(p, (uint32_t)b->chno, 1, ' '); }
	const char *bd = b->digital ? "DIG" : "ANA";
	color_t bc = b->digital ? RGB(240, 80, 30) : RGB(30, 150, 70);
	int bdw = gfx_text_w(&f_small, bd) + 12, bx1 = 214, bx0 = bx1 - bdw;
	// Ordinary receive only. Reuse all current state, top row, meters and other band.
	int sunlight = ui_setting(SET_THEME)->v == 18 && !gfx_out_mode &&
	               b->onrx && b->rx && !b->tx &&
	               b->mode == 1 && !b->typing && !b->vfo_here && !b->emerg && !b->nokey && b->call[0];
	char sun_name[64], sun_call[64], sun_zone[48];
	int sun_fx = 0, sun_cx = 0;
	if (sunlight) {
		strcpy(sun_name, b->n);
		strcpy(sun_call, b->call);
		strcpy(sun_zone, b->z);
		fit_dots(&f_big, sun_name, W - 16);
		fit_keep_suffix(&f_med, sun_call, b->where_len, W - 16);
		int fw = gfx_text_w(&f_tiny, b->fq);
		sun_fx = (W - fw) / 2;
		sun_cx = W - 8 - gfx_text_w(&f_tiny, ch);
		int zw = sun_fx - 4 - 8;
		if (zw < gfx_text_w(&f_tiny, "..") + 8 || sun_fx + fw + 4 > sun_cx ||
		    gfx_text_w(&f_big, sun_name) > W - 16 || gfx_text_w(&f_med, sun_call) > W - 16) sunlight = 0;
		else fit_dots(&f_tiny, sun_zone, zw);
		if (sunlight && b->where_len) {
			size_t sl = strlen(sun_call), ol = strlen(b->call);
			if (sl < b->where_len || ol < b->where_len ||
			    strcmp(sun_call + sl - b->where_len, b->call + ol - b->where_len)) sunlight = 0;
		}
	}
	int live = b->onrx && (b->tx || b->rx);
	color_t mc = b->tx ? RGB(240, 40, 30) : RGB(40, 210, 60);
	int lv = b->level > 15 ? 15 : b->level;
	for (int r = r0; r < r1; r++) {
		int yy = y + r;
		for (int k = 0; k < W; k++) row[k] = C_BG;
		gfx_item_t it[4]; int ni = 0;
		if (r < 20) {				// top row
			if (b->active && r >= 4 && r < 16) { int d = r - 4; int wdt = d <= 6 ? d + 1 : 12 - d; px_rect(row, 6, 6 + wdt, C_RED); }
			it[ni++] = (gfx_item_t){ &f_small, 22, (int16_t)(y + 0), C_TEXT, pl };
			it[ni++] = (gfx_item_t){ &f_small, 40, (int16_t)(y + 0), C_TEXT, bw };
			if (b->auto_pow) it[ni++] = (gfx_item_t){ &f_tiny, 56, (int16_t)(y + 3), C_CYAN, "AUTO" };
			gfx_text_row(row, 0, yy, W, it, ni);
			if (b->enc) shield_px(row, W / 2, r, r - 2);
			badge(row, bx0, bx1, r - 1, 18, bc);
			if (r >= 1 && r < 19) { gfx_item_t bi = { &f_small, (int16_t)(bx0 + 6), (int16_t)(y + 0), C_WHITE, bd }; gfx_text_row(row, 0, yy, W, &bi, 1); }
		} else if (sunlight && r < 50) {
			for (int k = 0; k < W; k++) row[k] = RGB(255, 219, 0);
			gfx_item_t t = { &f_big, (int16_t)((W - gfx_text_w(&f_big, sun_name)) / 2),
			                 (int16_t)(y + 20), RGB(0, 0, 0), sun_name };
			gfx_text_row(row, 0, yy, W, &t, 1);
		} else if (sunlight && r < 76) {
			for (int k = 0; k < W; k++) row[k] = C_WHITE;
			gfx_item_t t = { &f_med, (int16_t)((W - gfx_text_w(&f_med, sun_call)) / 2),
			                 (int16_t)(y + 51), RGB(0, 0, 0), sun_call };
			gfx_text_row(row, 0, yy, W, &t, 1);
		} else if (sunlight && r < 96) {
			for (int k = 0; k < W; k++) row[k] = C_WHITE;
			gfx_item_t details[3] = {
				{ &f_tiny, 8, (int16_t)(y + 78), RGB(0, 0, 0), sun_zone },
				{ &f_tiny, (int16_t)sun_fx, (int16_t)(y + 78), RGB(0, 0, 0), b->fq },
				{ &f_tiny, (int16_t)sun_cx, (int16_t)(y + 78), RGB(0, 0, 0), ch },
			};
			gfx_text_row(row, 0, yy, W, details, 3);
		} else if (r < 50) {			// channel name
			int ty = nf == &f_big ? 19 : nf == &f_med ? 22 : 25;
			if (b->typing && b->entry->channel[0]) {
				gfx_item_t t = { &f_big, (int16_t)(W / 2 - gfx_text_w(&f_big, b->n) / 2), (int16_t)(y + 19), C_CYAN, b->n };
				gfx_text_row(row, 0, yy, W, &t, 1);
			} else {
				gfx_item_t t = { nf, (int16_t)(W / 2 - namew / 2), (int16_t)(y + ty), b->tx ? C_RED : C_TEXT, b->n };
				gfx_text_row(row, 0, yy, W, &t, 1);
			}
		} else if (r < 76) {			// frequency
			const char *s = b->typing && b->entry->frequency[0] ? b->n : b->fq;
			gfx_item_t t = { ff, (int16_t)(W / 2 - gfx_text_w(ff, s) / 2), (int16_t)(y + 50), b->typing && b->entry->frequency[0] ? C_CYAN : b->tx ? C_RED : C_TEXT, s };
			gfx_text_row(row, 0, yy, W, &t, 1);
		} else if (r < 96) {			// zone | call info | CH n
			int chw = gfx_text_w(&f_small, ch);
			if (!(b->emerg && b->call[0])) {	// 1.8-homestead9: an emergency call uses the whole row
				it[ni++] = (gfx_item_t){ &f_small, 8, (int16_t)(y + 76), b->sb ? RGB(40, 120, 255) : RGB(40, 220, 60), b->z };
				it[ni++] = (gfx_item_t){ &f_small, (int16_t)(212 - chw), (int16_t)(y + 76), C_TEXT, ch };
			}
			if (b->emerg && b->call[0]) {	// 1.8-homestead9: "EMERGENCY" + caller across the whole row, in red
				int cw = gfx_text_w(&f_small, b->call);
				const font_t *ef = &f_small;
				if (cw > 204) { ef = &f_tiny; cw = gfx_text_w(ef, b->call); }
				strcpy(nk, b->call);
				if (cw > 204) fit_dots(ef, nk, 204);
				cw = gfx_text_w(ef, nk);
				it[ni++] = (gfx_item_t){ ef, (int16_t)(W / 2 - cw / 2), (int16_t)(y + (ef == &f_tiny ? 79 : 76)), C_RED, nk };
			} else if (b->call[0]) {
				int pad = b->where_len ? 3 : 6;
				int zl = 8 + gfx_text_w(&f_small, b->z) + pad, zr = 212 - chw - pad, avail = zr - zl;
				color_t cc = b->tx ? C_RED : b->nokey ? RGB(255, 150, 0) : (b->rx ? C_GREEN : C_CYAN);
				const font_t *cf = &f_small;
				int cy = y + 76;
				const char *ct = b->call;
				if (avail > 16) {
					int cw = gfx_text_w(cf, ct);
					if (cw > avail) { cf = &f_tiny; cy = y + 79; cw = gfx_text_w(cf, ct); }
					if (cw > avail) {
						strncpy(nk, b->call, sizeof nk - 1); nk[sizeof nk - 1] = 0;
						if (b->nokey) {
							int pfxw = gfx_text_w(cf, "NO KEY ");
							if (avail > pfxw + 14) fit_keep_suffix(cf, nk + 7, b->where_len, avail - pfxw);
							else strcpy(nk, "NO KEY");
						} else {
							fit_keep_suffix(cf, nk, b->where_len, avail);
						}
						ct = nk;
						cw = gfx_text_w(cf, ct);
					}
					if (cw <= avail) it[ni++] = (gfx_item_t){ cf, (int16_t)((zl + zr) / 2 - cw / 2), (int16_t)cy, cc, ct };
				}
			}
			gfx_text_row(row, 0, yy, W, it, ni);
		} else if (r < 115) {			// meter row
			int mr = r - 97;		// 0..17
			if (mr >= 0 && mr < 18) {
				// A/B square
				int e = mr < 2 ? 2 - mr : mr >= 16 ? mr - 15 : 0;
				px_rect(row, 6 + e, 26 - e, b->tx_other ? RGB(220, 30, 30) : RGB(245, 130, 20));
				gfx_item_t t = { &f_small, (int16_t)(16 - gfx_text_w(&f_small, b->sb ? "B" : "A") / 2), (int16_t)(y + 96), C_WHITE, b->sb ? "B" : "A" };
				gfx_text_row(row, 0, yy, W, &t, 1);
				// tick bar
				int mx0 = 32, mx1 = b->auto_pow ? 192 : 202;	// 1.8-homestead/12: room for [A] + TX power letter
				if (mr == 0 || mr == 17) px_rect(row, mx0, mx1, C_WHITE);
				else {
					row[mx0] = row[mx1 - 1] = C_WHITE;
					int inner = mx1 - 1 - (mx0 + 1);
					for (int k = mx0 + 1; k < mx1 - 1; k++) {
						int d = k - mx0 - 1;
						int tick = (d % 3) != 2;
						int filled = live && d * 15 < lv * inner;
						if (mr >= 3 && mr < 15 && tick) row[k] = filled ? mc : RGB(200, 200, 200);
						else if (filled && mr >= 2 && mr < 16) row[k] = gfx_blend(mc, C_BG, 6);
					}
				}
			}
			// 1.8-homestead (issue #260): the TX power this band's channel really transmits on, L / M / H, right after
			// the meter (green / yellow / red). Same value as the top-row letter, the red TX bar and the RF.
			if (r >= 97 && r < 97 + 18) {
				gfx_item_t mt[2]; int mni = 0;
				if (b->auto_pow) mt[mni++] = (gfx_item_t){ &f_tiny, 196, (int16_t)(y + 99), C_CYAN, "A" };
				mt[mni++] = (gfx_item_t){ &f_small, 206, (int16_t)(y + 96), pwc[b->power % 3], pl };
				gfx_text_row(row, 0, yy, W, mt, mni);
			}
		}
		gfx_row(0, yy, row, W);
	}
}

static void side_band(int sb, const ui_home_entry_t *entry)
{
	band_t b; memset(&b, 0, sizeof b);
	b.y = sb ? BB_Y : BA_Y; b.sb = sb; b.entry = entry;
	int onrx = rx_side_b() == sb;
	b.onrx = onrx;
	b.heard = other_shown() && onrx;
	b.active = side_b_now() == sb;
	if (rv.tx && radio_on_b()) b.active = (sb == (side_b_now() ^ 1));
	b.tx = onrx && rv.tx; b.tx_other = b.tx && radio_on_b(); b.rx = onrx && rv.rx;
	b.typing = onrx && entry && (entry->channel[0] || entry->frequency[0]);
	int ovfo, oz, oi; other_side(&ovfo, &oz, &oi);
	b.vfo_here = onrx ? !rv.ch : !strcmp(rv.b_name, "VFO");
	b.mode = onrx ? rv.mode : rv.b_mode;
	b.digital = b.mode != 0;
	if (onrx) {
		put_s(b.z, rv.ch ? zone_name(radio_zone()) : "VFO");
		b.chno = rv.ch;
		b.wide = rv.wide;
		b.power = radio_power_now();	// 1.8-homestead: the power this channel really uses (was the radio's setting)
		b.auto_pow = radio_power_is_auto_now();
	} else {
		put_s(b.z, b.vfo_here ? "VFO" : home_other_zone());
		b.chno = oi + 1;
		if (!ovfo) { const chan_t *c = zone_chan(oz, oi); b.wide = c->wide; }
		else { b.wide = rv.wide; }
		b.power = radio_power_at(ovfo, oz, oi);	// 1.8-homestead: with any SK2 override of that channel
		b.auto_pow = radio_power_is_auto(ovfo, oz, oi);
	}
	fit_dots(&f_small, b.z, 80);
	uint32_t hz = onrx ? (b.tx ? rv.tx_hz : rv.hz) : rv.b_hz;
	put_freq(b.fq, hz, 5);
	{
		int lk = 0;
		if (onrx) lk = radio_chan_enc_lock();
		else if (!ovfo) lk = chm_enc_lock(zone_chan(oz, oi));
		int txe = crypt_type() != PRIV_OFF && (lk == CH_ENC_FORCE_AES ? 1 : lk == CH_ENC_FORCE_CLEAR ? 0 : saved.x[100] != 0);
		b.enc = b.mode == 1 && (txe || (onrx && rv.rx && crypt_rx_state() == 1));
	}
	if (b.typing && entry->channel[0]) {
		int k = (int)strlen(entry->channel);
		for (int i = 0; i < 3; i++) b.n[i] = i < k ? entry->channel[i] : '-';
		b.n[3] = 0;
	} else if (b.typing && entry->frequency[0]) {
		char *p = b.n;
		int k = (int)strlen(entry->frequency);
		for (int i = 0; i < 7; i++) { if (i == (entry->wide ? 4 : 3)) *p++ = '.'; *p++ = i < k ? entry->frequency[i] : '-'; }
		*p = 0;
	} else if (b.vfo_here) {
		put_freq(b.n, hz, 5);
	} else put_s(b.n, onrx ? rv.name : rv.b_name);
	// meter level and call info of the side on the receiver
	if (onrx) {
		b.level = rv.tx ? (mic_seg >= 0 ? mic_seg : 5 + 5 * radio_power_now()) : rv.blocked ? 0 : rv.level;	// 1.8-homestead: the TX bar shows the power really sent
		char *p = b.call;
		if (rv.tx) { p = put_s(p, b.tx_other ? (sb ? "TX B " : "TX A ") : "TX "); p = put_u(p, radio_tx_seconds(), 1, ' '); p = put_s(p, " s"); }
		else if (rv.rx && rv.mode == 1) {
			int cs = crypt_rx_state();
			b.nokey = cs == 2;
			if (cs == 1) p = put_s(p, "ENC ");
			else if (cs == 2) p = put_s(p, "NO KEY ");	// 1.8-homestead9: encrypted, and this radio has no key for it
			if (rv.src) {
				if (dmr_call.alias[0] && !iddb_has(rv.src)) p = put_s(p, dmr_call.alias); else p = put_caller(p, rv.src, 0);
				char wh[20];
				if (put_where(wh, rv.src) != wh) {
					size_t cur_len = (size_t)(p - b.call), wl = strlen(wh);
					if (cur_len + 1 + wl < sizeof b.call) { p = put_s(p, " "); p = put_s(p, wh); b.where_len = (uint8_t)(wl + 1); }
				}
			}
			if (radio_emerg_rx_live()) {		// 1.8-homestead9: "EMERGENCY" + the caller (ENC / NO KEY kept in front)
				char who[64]; strncpy(who, b.call, 50); who[50] = 0;	// (fits b.call[64] after "EMERGENCY ")
				p = b.call; p = put_s(p, "EMERGENCY"); if (who[0]) { p = put_s(p, " "); p = put_s(p, who); }
				b.emerg = 1;
			}
		} else if (rv.scan) p = put_s(p, "SCAN");
	}
	if (!b.call[0] && !rv.tx && !rv.rx && radio_dw_reply_armed() && sb == (side_b_now() ^ 1)) put_s(b.call, sb ? "REPLY B" : "REPLY A");
	// field build 6: scanning steps every 80 ms, and each step redrew both bands five times (home_live calls five
	// home_* functions, each drawing both bands): too much for the panel, so keys and the power knob were starved.
	// Now a band is drawn only when what it shows changed, and only the rows that changed.
	if (band_valid[sb] && !memcmp(&b, &prev_band[sb], sizeof b)) return;
	int r0 = 0, r1 = BAND_H;
	if (band_valid[sb]) {
		band_t q = b; const band_t *o = &prev_band[sb];
		q.level = o->level; q.rx = o->rx;
		if ((ui_setting(SET_THEME)->v != 18 || b.rx == o->rx) && !memcmp(&q, o, sizeof q)) r0 = 96;	// only the meter (and the rows under it) changed: rows 96..BAND_H-1
	}
	band_draw(&b, r0, r1);
	prev_band[sb] = b; band_valid[sb] = 1;
}

static void home_cards(void)
{
	side_band(0, home_ent);
	side_band(1, home_ent);
}

void home_name(void) { home_cards(); }

void home_draw_frequency(const ui_home_entry_t *entry)
{
	home_ent = entry; home_typing = entry->channel[0] || entry->frequency[0];
	home_cards();
}

int side_b_now(void) { return saved.x[150] & 1; }	// 1.8: bits 1-4 hold the other side's squelch	// 1.1.2: side B in use (A/B, see ab_swap)
// 1.1.3: the row fits the card whatever it shows (B, SCAN, MON, NXDN96, D-STAR...): the roomiest layout that fits,
// then less padding, the mode in the small font, every pill in it, tighter still, and last short names (NX96, DSTAR,
// SQ4). In test1 NXDN96 and D-STAR ran off the card's edge
static const char *mode_brief(const char *s) { return !strcmp(s, "NXDN96") ? "NX96" : !strcmp(s, "D-STAR") ? "DSTAR" : s; }
static int pill_w(const font_t *f, const char *s, int pad) { int w = gfx_text_w(f, s) + 2 * pad; return w < 28 ? 28 : w; }
static int pill_at(int x, const char *s, color_t c, const font_t *f, int pad)
{
	int w = pill_w(f, s, pad);
	gfx_item_t it = { f, (int16_t)(x + (w - gfx_text_w(f, s)) / 2), (int16_t)(CHIP_Y + (f == &f_pill ? 4 : 5)), ink_on(c), s };	// 1.5: black on the light pills (Discord)
	gfx_text_round(x, CHIP_Y, w, 28, 14, c, C_CARD, &it, 1);	// the pill and its word in one go (issue #74)
	return x + w;
}
// the bubble pills of the old layout: the bands carry the channel, squelch, mode and DW now
void home_pills(void) { home_cards(); }

// APRS+: the S-meter of the APRS LoRa+ project: nine S segments and six above S9 (+10 to +60 dB, taller), each in its own
// colour from blue through green and yellow to red, a white tick at S9, the unlit ones faintly tinted so the scale shows,
// and the scale's numbers under it. S9 is -93 dBm (IARU, above 30 MHz), 6 dB a point.
static int s_seg_x(int i) { return 13 + i * 12 + (i >= 9 ? 10 : 0); }
static int8_t pk_lv; static uint16_t pk_ms;
static int mic_seg_now(void)
{
	int v = rv.tx && rv.mode ? c7_mic_peak() : rf_mic_level();
	if (!rv.tx) c7_mic_peak();
	if (v < 0 || !rv.tx || (rv.mode && radio_sending_data())) return -1;
	int n = 0; while (v) { n++; v >>= 1; }
	return n > 15 ? 15 : n;
}
// field build 4: the meters are in the bands
void home_meter(void) { home_cards(); }
void home_info(void) { home_cards(); }

static char *put_dpmr(char *p, uint32_t id)	// 1.7: a dPMR ID as a dPMR radio shows it ("1234567"), and your name for it
{
	p = dpmr_id_put(p, id);
	const char *nm = id < DPMR_RAW ? chans_tg_name(TGN_DPMR, id) : 0;
	if (nm) { p = put_s(p, "  "); p = put_s(p, nm); }
	return p;
}

// text that must stay inside a card: a smaller font first (medium -> small), then cut with ".." at the right edge
// the same as an item for gfx_text_panel (issue #74): buf holds the text (64 bytes)
// 1.7 test2: a call heard that the channel keeps from the speaker: "MUTED  DG-ID 15" (another code: its DG-ID, NAC,
// RAN, colour code or CAN) or "MUTED  not for this channel" (a talk group, list or ID not its own), in grey. It showed
// as a call playing, green, so two YSF radios on DG-ID 12 and 15 seemed to hear each other (the owner's test)
static void mute_text(char *t, int why, const char *code, uint32_t v, int hex)
{
	char *p = put_s(t, "MUTED  ");
	if (why != 1 || !code) { put_s(p, "not for this channel"); return; }
	p = put_s(p, code); *p++ = ' ';
	if (hex) { static const char hx[] = "0123456789ABCDEF"; for (int i = 8; i >= 0; i -= 4) *p++ = hx[(v >> i) & 15]; *p = 0; }
	else put_u(p, v, code[0] == 'D' ? 2 : 1, '0');
}
// the lower card of the old layout: now both side cards, and the DMR call lines go to the info line (home_info)
void home_side_b(void)
{
	home_cards();
	home_info();
}

// the bottom card of the old layout (GPS, battery: both in the status bar) is now the OEM-style softkey bar:
// Menu (OK) | ENC ON/OFF (P2 hold) | A/B (house key). Called every second, and it shows the Encrypt TX state.
// the OEM-style softkey bar: Menu (OK) | ENC ON/OFF (P2 hold) | A/B (house key). field build 3: composed in RAM and
// written once, only when something in it changed (it is called every second), so it never blinks.
// field build 4: the stock softkey bar: Menu (left) and A/B (right), white on black. Drawn once in one go.
// 1.8-homestead9: persistent Last Talker single-line banner at y = 260..279 (between Band B and Softkeys), 0-flicker cached
#define LT_Y 260
#define LT_H 20
typedef struct { uint8_t show, enc, emerg, where_len; char who[48], age[8]; } lt_cache_t;	// 1.8-homestead: +where_len for dist/bearing
static lt_cache_t prev_lt;
static uint8_t lt_valid;

void home_last_talker(void)
{
	if (ui_overlay_visible()) { lt_valid = 0; return; }
	lt_cache_t cur; memset(&cur, 0, sizeof cur);
	if (last_talker_on && dmr_last.src && !dmr_last.active) {
		cur.show = 1;
		cur.enc = dmr_last.encrypted;	// 0 clear, 1 AES, 2 NO KEY
		cur.emerg = dmr_last.emergency;	// 1.8-homestead9
		radio_fmt_age(dmr_last.age_ms, cur.age);
		char tmp[64], *tp;
		if (dmr_last.alias[0] && !iddb_has(dmr_last.src)) tp = put_s(tmp, dmr_last.alias);
		else tp = put_caller(tmp, dmr_last.src, 0);
		char wh[20];
		if (put_where(wh, dmr_last.src) != wh) {
			size_t wl = strlen(wh);
			size_t max_name = sizeof cur.who - 1 - (wl + 1);
			if ((size_t)(tp - tmp) > max_name) tmp[max_name] = 0;
			char *wp = put_s(cur.who, tmp);
			wp = put_s(wp, " "); put_s(wp, wh);
			cur.where_len = (uint8_t)(wl + 1);
		} else {
			strncpy(cur.who, tmp, sizeof cur.who - 1);
			cur.who[sizeof cur.who - 1] = 0;
		}
	}
	char mb[64]; farm_ui_missed_badge(mb);
	if (mb[0] && !(cur.show && cur.emerg)) {
		memset(&cur, 0, sizeof cur);
		cur.show = 2;
		fit_dots(&f_small, mb, SAFE_W - 12);
		strncpy(cur.who, mb, sizeof cur.who - 1);
	}
	if (lt_valid && !home_full && !memcmp(&cur, &prev_lt, sizeof cur)) return;
	prev_lt = cur; lt_valid = 1;
	if (cur.show == 2) {
		const char *hint = "Hold OK";
		char txt[48]; strcpy(txt, cur.who);
		int hw = gfx_text_w(&f_tiny, hint);
		const font_t *f = &f_small;
		int room = SAFE_W - 18 - hw;
		if (gfx_text_w(f, mb) <= room) { strncpy(txt, mb, sizeof txt - 1); txt[sizeof txt - 1] = 0; }
		else {
			f = &f_tiny;
			if (strlen(mb) < sizeof txt) { strcpy(txt, mb); fit_dots(f, txt, room); }
		}
		color_t bg = mc_unseen() ? RGB(150, 80, 0) : C_CARD;
		gfx_item_t it[2] = {
			{ f, 6, (int16_t)(LT_Y + (f == &f_small ? 2 : 4)), C_WHITE, txt },
			{ &f_tiny, (int16_t)(SAFE_W - 6 - hw), (int16_t)(LT_Y + 4), C_WHITE, hint }
		};
		gfx_text_panel(0, LT_Y, SAFE_W, LT_H, bg, it, 2);
		return;
	}
	color_t *row = ui_line;
	const font_t *af = cur.where_len ? &f_tiny : &f_small;
	int ay = cur.where_len ? LT_Y + 4 : LT_Y + 2;
	int agew = cur.show ? gfx_text_w(af, cur.age) : 0;
	const char *bt = cur.enc == 2 ? "NO KEY" : "AES";
	color_t bcol = cur.enc == 2 ? RGB(230, 120, 0) : RGB(40, 110, 230);
	int bx1 = 214, bx0 = bx1 - (gfx_text_w(&f_small, bt) + 10);
	int agex = cur.enc ? (bx0 - (cur.where_len ? 4 : 6) - agew) : (212 - agew);
	const char *lbl = cur.emerg ? "EMERG" : "Last:";	// 1.8-homestead9: an emergency call stays marked on the banner
	int lblw = gfx_text_w(&f_small, lbl);
	int whox = 6 + lblw + (cur.where_len ? 3 : 4);
	int maxw = agex - (cur.where_len ? 4 : 6) - whox;
	const font_t *wf = &f_small;
	int wy = LT_Y + 2;
	if (cur.show && maxw > 12) {
		if (gfx_text_w(wf, cur.who) > maxw) { wf = &f_tiny; wy = LT_Y + 4; }
		if (gfx_text_w(wf, cur.who) > maxw) fit_keep_suffix(wf, cur.who, cur.where_len, maxw);
	}
	for (int r = 0; r < LT_H; r++) {
		int yy = LT_Y + r;
		for (int k = 0; k < SAFE_W; k++) row[k] = C_BG;
		if (cur.show) {
			gfx_item_t it[3]; int ni = 0;
			it[ni++] = (gfx_item_t){ &f_small, 6, (int16_t)(LT_Y + 2), cur.emerg ? C_RED : C_DIM, lbl };
			if (maxw > 12) it[ni++] = (gfx_item_t){ wf, (int16_t)whox, (int16_t)wy, C_TEXT, cur.who };
			it[ni++] = (gfx_item_t){ af, (int16_t)agex, (int16_t)ay, C_DIM, cur.age };
			gfx_text_row(row, 0, yy, SAFE_W, it, ni);
			if (cur.enc) {
				badge(row, bx0, bx1, r - 2, 16, bcol);
				if (r >= 2 && r < 18) {
					gfx_item_t bi = { &f_small, (int16_t)(bx0 + 5), (int16_t)(LT_Y + 1), C_WHITE, bt };
					gfx_text_row(row, 0, yy, SAFE_W, &bi, 1);
				}
			}
		}
		gfx_row(0, yy, row, SAFE_W);
	}
}

void home_gps(void)
{
	static int drawn;
	if (ui_overlay_visible()) { drawn = 0; return; }
	if (drawn && !home_full) return;
	drawn = 1;
	color_t *row = ui_line;
	gfx_item_t it[2] = { { &f_med, 10, (int16_t)(SK_Y + 1), C_TEXT, "Menu" },
		{ &f_med, (int16_t)(210 - gfx_text_w(&f_med, "A/B")), (int16_t)(SK_Y + 1), C_TEXT, "A/B" } };
	for (int yy = SK_Y - 4; yy < SAFE_H; yy++) {
		for (int k = 0; k < SAFE_W; k++) row[k] = C_BG;
		if (yy >= SK_Y) gfx_text_row(row, 0, yy, SAFE_W, it, 2);
		gfx_row(0, yy, row, SAFE_W);
	}
}

// field build 4: the stock status bar: GPS pin at the left, "DW" centred while dual watch is on, battery at the right,
// and a thin white line under it. Composed row by row and written once.
void home_status(void)
{
	color_t *row = ui_line;
	int gps_on = ui_gps_on();
	color_t pin = !gps_on ? C_DIM : gps.fix ? C_GREEN : C_TEXT;
	int pct = rv.battery > 100 ? 100 : rv.battery, bars = (pct + 24) / 25;
	int bx1 = 214, bx0 = 190;
	for (int yy = 0; yy <= ST_LINE; yy++) {
		for (int k = 0; k < SAFE_W; k++) row[k] = yy == ST_LINE ? C_WHITE : C_BG;
		if (yy < ST_LINE) {
			{	// map pin: round head with a hole, tapering to a point
				int cx = 15, cy = 8;
				for (int k = cx - 6; k <= cx + 6; k++) {
					int dx = k - cx, dy = yy - cy, d2 = dx * dx + dy * dy;
					if (yy >= cy - 6 && yy <= cy + 3 && d2 <= 30 && d2 >= 8) row[k] = pin;
				}
				if (yy > cy + 3 && yy <= cy + 11) { int w = yy < cy + 7 ? 3 - (yy - cy - 4) : (cy + 11 - yy) / 2; if (w < 0) w = 0; px_rect(row, cx - w, cx + w + 1, pin); }
			}
			if (gps_check_suspect()) {
				gfx_item_t gt = { &f_tiny, 26, 3, C_ORANGE, "GPS?" };
				gfx_text_row(row, 0, yy, SAFE_W, &gt, 1);
			}
			if (rv.dual) {
				int dwa = radio_dw_reply_armed();
				const char *dws = dwa ? (side_b_now() ? "DW A" : "DW B") : "DW";
				gfx_item_t t = { &f_small, (int16_t)(SAFE_W / 2 - gfx_text_w(&f_small, dws) / 2), 1, dwa ? C_CYAN : C_TEXT, dws };
				gfx_text_row(row, 0, yy, SAFE_W, &t, 1);
			}
			if (yy >= 5 && yy < 18) {
				int e = (yy == 5 || yy == 17);
				for (int k = bx0; k < bx1; k++) if (e || k == bx0 || k == bx1 - 1) row[k] = C_WHITE;
				if (yy >= 8 && yy < 15 && rv.battery_mv) for (int i = 0; i < bars; i++) px_rect(row, bx0 + 3 + i * 5, bx0 + 6 + i * 5, C_WHITE);
			}
			if (yy >= 9 && yy < 14) px_rect(row, bx1, bx1 + 2, C_WHITE);
		}
		gfx_row(0, yy, row, SAFE_W);
	}
}

// field build 3: every part of the home screen paints its whole area opaquely in one go, so a redraw while home is
// already showing (A/B swap, P2 Encrypt TX, VFO/zone keys, a toast ending) does not clear the screen first: it repaints
// in place. Only coming to home from another screen clears it (and the strip the LCD bezel covers, as before).
static int home_prev_screen = 0;
void home_render(const ui_home_entry_t *entry)
{
	home_ent = entry; home_typing = entry->channel[0] || entry->frequency[0];
	if (!home_prev_screen) gfx_clear(C_BG);
	home_prev_screen = 1;
	band_valid[0] = band_valid[1] = 0;	// field build 6: a full home draw paints both bands again
	home_status();
	home_full = 1;
	home_cards();
	gfx_fill(0, ST_LINE + 1, SAFE_W, BA_Y - ST_LINE - 1, C_BG);
	gfx_fill(0, BA_Y + BAND_H, SAFE_W, BB_Y - (BA_Y + BAND_H), C_BG);
	lt_valid = 0;
	home_last_talker();
	home_gps();
	home_full = 0;
}

void home_update_mic(int visible)	// 10 times a second
{
	if (pk_lv > rv.level && (pk_ms += 100) >= 2000) { pk_lv = 0; if (visible) home_meter(); }	// (PR #218) the peak let go
	int m = mic_seg_now();
	if (m != mic_seg) {
		mic_seg = m;
		if (visible) home_meter();
	}
}

void home_digital_refresh(int visible)
{
	uint32_t gmu = visible && rv.rx && voice_gated() ? (uint32_t)radio_gate_why() << 29 : 0;	// 1.7 test2: muted or playing redraws the card
	if (visible && rv.mode == 6) {
		static uint32_t ysig;
		uint32_t s = ysf.ids ^ (rv.rx ? 0x80000000u : 0) ^ ((uint32_t)ysf.dt << 24) ^ ((uint32_t)ysf.dgid << 16) ^ gmu;
		if (s != ysig) { ysig = s; home_side_b(); home_info(); }
	}
	if (visible && (rv.mode == 3 || rv.mode == 4)) {
		static uint32_t nsig;
		uint32_t s = nxdn.src ^ ((uint32_t)nxdn.dst << 16) ^ nxdn.ids ^ (rv.rx ? 0x80000000u : 0) ^ ((uint32_t)nxdn.ran << 24) ^ gmu;
		if (s != nsig) { nsig = s; home_side_b(); }
	}
	if (visible && (rv.mode == 5 || rv.mode == 7 || rv.mode == 8)) {	// dPMR, M17, D-STAR
		static uint32_t osig;
		uint32_t h = 5381;
		const char *ss = rv.mode == 7 ? m17.src : rv.mode == 8 ? dstar.my : "";
		for (; *ss; ss++) h = h * 33 + (uint8_t)*ss;
		if (rv.mode == 8) for (ss = dstar.text; *ss; ss++) h = h * 33 + (uint8_t)*ss;
		uint32_t s2 = h ^ (rv.rx ? 0x80000000u : 0) ^ (rv.mode == 5 ? dpmr.id ^ dpmr.to << 8 ^ (uint32_t)(uint8_t)dpmr.cc << 20 : 0) ^ (rv.mode == 7 ? (uint32_t)m17.can << 24 : 0) ^ (uint32_t)rv.mode << 28 ^ gmu;
		if (s2 != osig) { osig = s2; home_side_b(); }
	}
	if (visible && rv.mode == 2) {
		static uint32_t sig;
		uint32_t s = p25.tg ^ (p25.src << 3) ^ ((uint32_t)p25.nac << 20) ^ ((uint32_t)p25.alg << 12) ^ ((uint32_t)p25.prot << 9) ^ (rv.rx ? 0x80000000u : 0) ^ p25.lc_ok ^ gmu;
		if (s != sig) { sig = s; home_side_b(); }
	}
}

void home_left(void) { home_prev_screen = 0; band_valid[0] = band_valid[1] = 0; lt_valid = 0; }
