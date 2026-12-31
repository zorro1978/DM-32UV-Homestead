// SPDX-License-Identifier: GPL-3.0-or-later
#include "launcher.h"
#include "chrome.h"
#include "fonts.h"
#include "gfx.h"
#include "icons.h"
#include "inbox.h"
#include "route.h"
#include "radio.h"
#include "ui.h"
extern color_t ui_line[SAFE_W];	// Homestead build 5: shared line buffer (home.c)

// ---- apps ----
// Homestead build 2: the phone-style icon grid is replaced by a stock Baofeng DM-32UV style numbered list menu:
// header "Menu ... n/N", numbered rows, the selected row a flat cyan bar, softkeys "Select" / "Back" at the bottom.
// The apps[] order is kept (the website builder's hide mask "WXAPPS" uses bit i for apps[i]); menu_order[] gives the
// order on the menu. GAMES is left out. The former broadcast FM slot is reserved (do not renumber).
typedef struct { const char *name; uint8_t icon; color_t color; uint8_t id; } app_t;
static const app_t apps[] = {
	{ "DIGITAL", IC_P25, C_PURPLE, A_DV }, { "SCOPE", IC_SCOPE, C_GREEN, A_SCOPE }, { "SCAN", IC_SCAN, C_RED, A_SCAN },
	{ "CONTACTS", IC_CONTACTS, C_BLUE, A_CONTACTS }, { "ZONES", IC_ZONES, C_TEAL, A_ZONES },
	{ "CHANNELS", IC_CHANNELS, C_GREEN, A_CHANNELS }, { "RECENT", IC_RECENT, C_ORANGE, A_RECENT },
	{ "APRS", IC_APRS, C_GREEN, A_APRS }, { "SAT", IC_SAT, C_ORANGE, A_SAT },
	{ "WEATHER", IC_WEATHER, C_CYAN, A_WEATHER }, { "REPEATERS", IC_REPEAT, C_TEAL, A_REPEAT }, { 0, 0, 0, A_FM },
	{ "PAGER", IC_PAGER, C_PURPLE, A_PAGER }, { "DUAL", IC_DUAL, C_ORANGE, A_DUAL }, { "CLOCK", IC_RECENT, C_BLUE, A_CLOCK },
	{ "SIGNALS", IC_PAGER, C_ORANGE, A_SIGNALS }, { "HUNT", IC_SCAN, C_RED, A_HUNT }, { "TOOLS", IC_TOOLS, C_GRAY, A_TOOLS }, { "GPS", IC_GPS, C_BLUE, A_GPS }, { "CB", IC_RADIO, C_ORANGE, A_CB },
	{ "IMAGES", IC_IMAGE, C_TEAL, A_IMAGES },
	{ "MESSAGES", IC_MAIL, C_GREEN, A_MSGS },
};
static const app_t dock[] = {
	{ "CALL", IC_PHONE, C_GREEN, A_CALL }, { "TEXT", IC_CHAT, C_PURPLE, A_TEXT }, { "RADIO", IC_RADIO, C_BLUE, A_NONE },
	{ "SETUP", IC_SETTINGS, C_GRAY, A_NONE },
};
#define NAPPS ((int)(sizeof apps / sizeof apps[0]))
static const volatile struct { char magic[8]; uint32_t hide; } appmask = { "WXAPPS", 0 };

// Homestead build 4: the stock Baofeng DM-32UV (L01.048) main menu: centred "Menu", 8 rows of a colour icon and a white
// label, the selected row a light-grey bar with black text, a thin scrollbar at the right, softkeys OK | BACK.
// Rows, header, scrollbar and softkeys are composed row by row in RAM and written once (no clear first: issue #74).
enum { M_APP = 0, M_CALL, M_TEXT, M_SETUP };
enum { I_PERSON, I_SCAN, I_GLOBE, I_SMS, I_LOG, I_GEAR, I_ROAM, I_GNSS, I_CHAN, I_DUAL, I_DIGI, I_CALL, I_TEXT, I_WX,
	I_FM, I_CB, I_SCOPE, I_APRS, I_SAT, I_PAGE, I_CLOCK, I_SIG, I_HUNT, I_IMG, I_TOOLS };
typedef struct { uint8_t kind; uint8_t id; const char *name; uint8_t icon; } menu_t;
static const menu_t menu_order[] = {
	// stock 048 menu
	{ M_APP, A_CONTACTS, "Talk Group", I_PERSON }, { M_APP, A_SCAN, "Scan", I_SCAN }, { M_APP, A_ZONES, "Zone", I_GLOBE },
	{ M_APP, A_FARM, "Farm Tools", I_HUNT },	// homestead17c: right under Zone
	{ M_APP, A_MSGS, "SMS", I_SMS }, { M_APP, A_RECENT, "Call Log", I_LOG }, { M_SETUP, 0, "Settings", I_GEAR },
	{ M_APP, A_REPEAT, "Roaming", I_ROAM }, { M_APP, A_GPS, "GNSS", I_GNSS },
	// WaveX extras, same style
	{ M_APP, A_CHANNELS, "Channel", I_CHAN }, { M_APP, A_DUAL, "Dual Watch", I_DUAL }, { M_APP, A_DV, "Digital / DMR", I_DIGI },
	{ M_CALL, 0, "Call", I_CALL }, { M_TEXT, 0, "Text", I_TEXT }, { M_APP, A_WEATHER, "Weather (NOAA)", I_WX },
	{ M_APP, A_CB, "CB", I_CB }, { M_APP, A_SCOPE, "Scope", I_SCOPE },
	{ M_APP, A_APRS, "APRS", I_APRS }, { M_APP, A_SAT, "Satellites", I_SAT }, { M_APP, A_PAGER, "Pager", I_PAGE },
	{ M_APP, A_CLOCK, "Clock", I_CLOCK }, { M_APP, A_SIGNALS, "Signals", I_SIG }, { M_APP, A_HUNT, "Hunt", I_HUNT },
	{ M_APP, A_IMAGES, "Images", I_IMG }, { M_APP, A_TOOLS, "Tools", I_TOOLS },
};
#define NMENU ((int)(sizeof menu_order / sizeof menu_order[0]))

static struct {
	int selected, last_page, visible_count;
	uint8_t visible[NMENU];
} launcher = { .last_page = -1, .visible_count = -1 };

static int app_index(int id) { for (int i = 0; i < NAPPS; i++) if (apps[i].id == id) return i; return -1; }
static void vis_init(void)
{
	launcher.visible_count = 0;
	for (int pass = 0; pass < 2; pass++) {
		launcher.visible_count = 0;
		for (int i = 0; i < NMENU; i++) {
			if (!pass && menu_order[i].kind == M_APP) {
				int a = app_index(menu_order[i].id);
				if (a >= 0 && (appmask.hide >> a & 1)) continue;
			}
			launcher.visible[launcher.visible_count++] = (uint8_t)i;
		}
		if (launcher.visible_count) break;
	}
}
#define NV (launcher.visible_count < 0 ? (vis_init(), launcher.visible_count) : launcher.visible_count)
#define MI(i) menu_order[launcher.visible[i]]

#define HDR_H	34
#define ROW_H	30
#define LIST_Y	36
#define ROWS	8
#define SK_Y	284
#define SEL_BG	RGB(225, 225, 225)

static void menu_open(int i)
{
	if (i < 0 || i >= NV) return;
	const menu_t *m = &MI(i);
	if (m->kind == M_SETUP) { ui_open_settings_root(); return; }
	if (m->kind == M_CALL) { open_app(A_CALL); return; }
	if (m->kind == M_TEXT) { open_app(A_TEXT); return; }
	// Homestead build 6: Scan as on the stock 048: start (or stop) scanning and go straight to the home screen
	if (m->id == A_SCAN) { radio_scan(!radio_scanning()); ui_open_home(); return; }
	open_app(m->id);
}

// 16x16 pixel icons, drawn as characters: '.' none
static const char *const icon_art[][16] = {
	[I_PERSON] = { "................", ".....oooo.......", "....oooooo......", "....oooooo......", "....oooooo......", ".....oooo.......", "................", "...oooooooo.....", "..oooooooooo....", ".oooooooooooo...", ".oooooooooooo...", ".oooooooooooo...", ".oooooooooooo...", "................", "................", "................" },
	[I_SCAN] = { "................", ".....bbbbbb.....", "...bb......bb...", "..b...bbbb...b..", ".b..bb....bb..b.", ".b.b...ww...b.b.", "b..b..wwww..b..b", "b..b..wwww..b..b", "b..b...ww...b.b.", ".b..bb....bb..b.", "..b...bbbb...b..", "...bb......bb...", ".....bbbbbb.....", "................", "................", "................" },
	[I_GLOBE] = { "................", ".....cccccc.....", "...cccwccwccc...", "..cccwccccwccc..", ".cccwwwwwwwwccc.", ".cccwccccccwccc.", ".cccwwwwwwwwccc.", ".cccwwwwwwwwccc.", ".cccwccccccwccc.", ".cccwwwwwwwwccc.", "..cccwccccwccc..", "...cccwccwccc...", ".....cccccc.....", "................", "................", "................" },
	[I_SMS] = { "................", "................", "..bbbbbbbbbbbb..", "..bwwwwwwwwwwb..", "..bwbwwwwwwbwb..", "..bwwbwwwwbwwb..", "..bwwwbwwbwwwb..", "..bwwwwbbwwwwb..", "..bwwwwwwwwwwb..", "..bbbbbbbbbbbb..", "................", "................", "................", "................", "................", "................" },
	[I_LOG] = { "................", "..ggg...........", ".gggg...........", ".gggg...........", "..ggg...........", "..gggg..........", "...gggg.........", "....gggg........", ".....ggggg......", "......gggggg....", ".......ggggggg..", "........gggggg..", ".........gggg...", "................", "................", "................" },
	[I_GEAR] = { "................", "......cccc......", "..c...cccc...c..", "..cc.cccccc.cc..", "...cccccccccc...", "....ccc..ccc....", ".ccccc....ccccc.", ".ccccc....ccccc.", ".ccccc....ccccc.", ".ccccc....ccccc.", "....ccc..ccc....", "...cccccccccc...", "..cc.cccccc.cc..", "..c...cccc...c..", "......cccc......", "................" },
	[I_ROAM] = { "................", "................", "..rrr.rrr.bbb...", "..rrr.rrr.bbb...", "..rrr.rrr.bbb...", "................", "..ggg.yyy.rrr...", "..ggg.yyy.rrr...", "..ggg.yyy.rrr...", "................", "..bbb.ggg.yyy...", "..bbb.ggg.yyy...", "..bbb.ggg.yyy...", "................", "................", "................" },
	[I_GNSS] = { "................", "..........ww....", ".........wwww...", "........wwwww...", ".......wwwww....", "..w...wwwww.....", ".www.wwwww......", "..wwwwwww.......", "...wwwww.ww.....", "....www.wwww....", ".....w...ww.....", "......ww........", ".....wwww.......", "....wwwwww......", "................", "................" },
	[I_CHAN] = { "................", "..gggggggggggg..", "..gwwwwwwwwwwg..", "..gwggggggggwg..", "..gwwwwwwwwwwg..", "..gwggggggggwg..", "..gwwwwwwwwwwg..", "..gggggggggggg..", ".....gg..gg.....", "....gggggggg....", "................", "................", "................", "................", "................", "................" },
	[I_DUAL] = { "................", "..oooooooo......", "..o......o......", "..o......o......", "..oooooooo......", "................", "......bbbbbbbb..", "......b......b..", "......b......b..", "......bbbbbbbb..", "................", "................", "................", "................", "................", "................" },
	[I_DIGI] = { "................", "....pppppppp....", "...pppppppppp...", "...pp.pppp.pp...", "...pppppppppp...", "...pp.pppp.pp...", "...pppppppppp...", "....pppppppp....", "......pppp......", ".......pp.......", "................", "................", "................", "................", "................", "................" },
	[I_CALL] = { "................", "..ggg...........", ".gggg...........", ".gggg...........", "..ggg...........", "..gggg..........", "...gggg.........", "....gggg........", ".....ggggg......", "......gggggg....", ".......ggggggg..", "........gggggg..", ".........gggg...", "................", "................", "................" },
	[I_TEXT] = { "................", "..pppppppppppp..", ".pppppppppppppp.", ".ppwppwppwppppp.", ".pppppppppppppp.", ".pppppppppppppp.", "..pppppppppppp..", "....ppp.........", "...pp...........", "................", "................", "................", "................", "................", "................", "................" },
	[I_WX] = { "................", "................", "......cccc......", "....cccccccc....", "...cccccccccc...", ".wwccccccccccw..", ".wwwwwwwwwwwwww.", "wwwwwwwwwwwwwwww", ".wwwwwwwwwwwwww.", "................", "...b...b...b....", "................", "................", "................", "................", "................" },
	[I_FM] = { "................", "..........pp....", ".........pp.....", "ppppppppppp.....", "p.........p.....", "p.ppp.ppp.p.....", "p.ppp.ppp.p.....", "p.........p.....", "ppppppppppp.....", "................", "................", "................", "................", "................", "................", "................" },
	[I_CB] = { "................", "..........oo....", ".........oo.....", "ooooooooooo.....", "o.........o.....", "o.ooo.ooo.o.....", "o.ooo.ooo.o.....", "o.........o.....", "ooooooooooo.....", "................", "................", "................", "................", "................", "................", "................" },
	[I_SCOPE] = { "................", ".gggggggggggggg.", ".g............g.", ".g....g.......g.", ".g...g.g...g..g.", ".g..g...g.g.g.g.", ".g.g.....g...gg.", ".gg...........g.", ".gggggggggggggg.", "................", "................", "................", "................", "................", "................", "................" },
	[I_APRS] = { "................", ".......gg.......", "......gggg......", ".....gggggg.....", "....ggg..ggg....", "...ggg....ggg...", "..ggg......ggg..", ".ggg........ggg.", "................", "......gg........", "......gg........", "................", "................", "................", "................", "................" },
	[I_SAT] = { "....oo..........", "...oooo.........", "....oooo........", ".....oooo.......", "......oooooo....", ".......oooooo...", "........oooo....", "......o..oo.....", ".....o..........", "....o...oooo....", "...o...oooooo...", "........oooo....", "................", "................", "................", "................" },
	[I_PAGE] = { "................", "...pppppppppp...", "...pwwwwwwwwp...", "...pwppppppwp...", "...pwwwwwwwwp...", "...pwpwpwpwwp...", "...pwwwwwwwwp...", "...pppppppppp...", "................", "................", "................", "................", "................", "................", "................", "................" },
	[I_CLOCK] = { "................", ".....bbbbbb.....", "...bbbwbbbbbb...", "..bbbbwbbbbbbb..", ".bbbbbwbbbbbbbb.", ".bbbbbwwwwbbbbb.", ".bbbbbbbbbbbbbb.", ".bbbbbbbbbbbbbb.", "..bbbbbbbbbbbb..", "...bbbbbbbbbb...", ".....bbbbbb.....", "................", "................", "................", "................", "................" },
	[I_SIG] = { "................", ".............oo.", ".............oo.", ".........oo..oo.", ".........oo..oo.", ".....oo..oo..oo.", ".....oo..oo..oo.", ".oo..oo..oo..oo.", ".oo..oo..oo..oo.", ".oo..oo..oo..oo.", "................", "................", "................", "................", "................", "................" },
	[I_HUNT] = { "................", ".......rr.......", ".......rr.......", "....rr.rr.rr....", "...r...rr...r...", "..r....rr....r..", ".rrrrrrrrrrrrrr.", "..r....rr....r..", "...r...rr...r...", "....rr.rr.rr....", ".......rr.......", ".......rr.......", "................", "................", "................", "................" },
	[I_IMG] = { "................", ".cccccccccccccc.", ".cwwccccccccccc.", ".cwwcccccccceec.", ".cccccccccceecc.", ".cccccccceecccc.", ".cccceecccccccc.", ".ccceeeeccccccc.", ".cceeeeeecccccc.", ".cccccccccccccc.", "................", "................", "................", "................", "................", "................" },
	[I_TOOLS] = { "................", "..ww........ww..", "..www......www..", "...www....www...", "....www..www....", ".....wwwwww.....", "......wwww......", ".....wwwwww.....", "....www..www....", "...www....www...", "..www......www..", "..ww........ww..", "................", "................", "................", "................" },
};

static color_t icon_color(char c)
{
	switch (c) {
	case 'w': return C_WHITE;
	case 'o': return RGB(245, 140, 30);
	case 'b': return RGB(40, 120, 240);
	case 'c': return RGB(40, 190, 230);
	case 'g': return RGB(50, 200, 70);
	case 'r': return RGB(230, 50, 40);
	case 'y': return RGB(245, 210, 40);
	case 'p': return RGB(190, 90, 240);
	case 'e': return RGB(60, 160, 60);
	}
	return C_BG;
}

static void icon_row(color_t *row, int ic, int ir, int x0, int sel)
{
	if (ir < 0 || ir >= 16 || ic < 0 || ic >= (int)(sizeof icon_art / sizeof icon_art[0]) || !icon_art[ic][0]) return;
	const char *a = icon_art[ic][ir];
	for (int k = 0; k < 16; k++) {
		if (a[k] == '.') continue;
		color_t c = icon_color(a[k]);
		if (sel && a[k] == 'w') c = RGB(90, 90, 90);
		row[x0 + k] = c;
	}
}

static void header(void)
{
	color_t *row = ui_line;
	gfx_item_t it = { &f_med, (int16_t)(SAFE_W / 2 - gfx_text_w(&f_med, "Menu") / 2), 5, C_TEXT, "Menu" };
	for (int yy = 0; yy < HDR_H; yy++) {
		for (int k = 0; k < SAFE_W; k++) row[k] = C_BG;
		gfx_text_row(row, 0, yy, SAFE_W, &it, 1);
		gfx_row(0, yy, row, SAFE_W);
	}
}

static int top_of(int sel) { int t = sel / ROWS * ROWS; return NV > ROWS && t > NV - ROWS ? NV - ROWS : t; }

static void row(int i, int top)
{
	int y = LIST_Y + (i - top) * ROW_H;
	if (y + ROW_H > SK_Y - 2) return;
	int sel = i == launcher.selected;
	color_t bg = sel ? SEL_BG : C_BG, fg = sel ? RGB(0, 0, 0) : C_TEXT;
	color_t *rw = ui_line;
	gfx_item_t it[2]; int ni = 0;
	char b[8] = "";
	int ic = -1;
	if (i < NV) {
		const menu_t *m = &MI(i);
		ic = m->icon;
		it[ni++] = (gfx_item_t){ &f_med, 40, (int16_t)(y + 3), fg, m->name };
		if (m->kind == M_APP && m->id == A_MSGS && inbox_unread()) {
			char *p = b; int nb = inbox_unread();
			*p++ = '('; if (nb > 9) *p++ = '9'; else *p++ = (char)('0' + nb); if (nb > 9) *p++ = '+'; *p++ = ')'; *p = 0;
			it[ni++] = (gfx_item_t){ &f_small, (int16_t)(206 - gfx_text_w(&f_small, b)), (int16_t)(y + 7), sel ? RGB(0, 0, 0) : C_ORANGE, b };
		}
	}
	// scrollbar: thin track, white thumb
	int track0 = LIST_Y, track1 = LIST_Y + ROWS * ROW_H - 2;
	int th = NV > ROWS ? (track1 - track0) * ROWS / NV : track1 - track0;
	int tmax = NV - ROWS; if (tmax < 1) tmax = 1;
	int ty = track0 + (NV > ROWS ? (track1 - track0 - th) * top / tmax : 0);
	for (int yy = y; yy < y + ROW_H; yy++) {
		for (int k = 0; k < SAFE_W; k++) rw[k] = (sel && k < 210) ? bg : C_BG;
		if (yy >= track0 && yy < track1) { rw[214] = RGB(70, 70, 70); if (yy >= ty && yy < ty + th) { rw[213] = C_WHITE; rw[214] = C_WHITE; rw[215] = C_WHITE; } }
		if (ic >= 0) icon_row(rw, ic, yy - (y + 7), 12, sel);
		if (ni) gfx_text_row(rw, 0, yy, SAFE_W, it, ni);
		gfx_row(0, yy, rw, SAFE_W);
	}
}

static void softkeys(void)
{
	color_t *row = ui_line;
	gfx_item_t it[2] = { { &f_med, 10, (int16_t)(SK_Y + 1), C_TEXT, "OK" },
		{ &f_med, (int16_t)(210 - gfx_text_w(&f_med, "BACK")), (int16_t)(SK_Y + 1), C_TEXT, "BACK" } };
	for (int yy = SK_Y - 4; yy < SAFE_H; yy++) {
		for (int k = 0; k < SAFE_W; k++) row[k] = C_BG;
		if (yy >= SK_Y) gfx_text_row(row, 0, yy, SAFE_W, it, 2);
		gfx_row(0, yy, row, SAFE_W);
	}
}

static void list_draw(void)
{
	int top = top_of(launcher.selected);
	for (int r = 0; r < ROWS; r++) row(top + r, top);
}

void apps_draw(void)
{
	if (launcher.selected >= NV) launcher.selected = 0;
	gfx_fill(0, 0, SAFE_W, SAFE_H, C_BG);
	header();
	list_draw();
	softkeys();
}

void ui_demo_open(int i)
{
	if (i == 999) { ui_open_about(); return; }	// tests: the About screen (EA7JRS)
	if (i == 998) { ui_open_settings_root(); return; }	// tests: Settings
	if (i >= 200 && i < 200 + A_NONE) { open_app(i - 200); return; }	// any app by its number (tests)
	if (i >= 100) {			// a tool: 100 graph, 101 tone scan, 102 Morse, 103 S-meter, 104 waypoints, 105 DTMF, 106 WIRES-X, 107 network, 108 reference, 109 radio check, 110 DMR check
		static const uint8_t t[] = { A_RSSI, A_TONE, A_MORSE, A_SMETER, A_WAYPT, A_DTMF, A_WIRESX, A_NET, A_REF, A_RADIOCHK, A_DMRCHK };
		if (i - 100 < (int)sizeof t) open_app(t[i - 100]);
		return;
	}
	if (i < 0 || i == NAPPS + 2) { ui_open_home(); return; }
	if (i >= NAPPS + 4) return;
	if (i == NAPPS + 3) { ui_open_settings_root(); return; }
	open_app(i < NAPPS ? apps[i].id : dock[i - NAPPS].id);
}

static int typed = -1;	// two-digit entry: first digit typed, -1 none

void apps_key(int k)
{
	int nv = NV, old = launcher.selected;
	if (launcher.selected >= nv) launcher.selected = 0;
	if (k == K_BACK) { typed = -1; ui_open_home(); return; }
	if (k == K_OK) { typed = -1; menu_open(launcher.selected); return; }
	if (k == K_DOWN || k == K_P2) { typed = -1; launcher.selected = (launcher.selected + 1) % nv; }
	else if (k == K_UP || k == K_P1) { typed = -1; launcher.selected = (launcher.selected + nv - 1) % nv; }
	else if (k >= K_0 && k <= K_9) {
		int d = k - K_0;
		if (typed < 0) {
			typed = d;
			if (d >= 1 && d <= nv) launcher.selected = d - 1;
		} else {
			int n = typed * 10 + d;
			typed = -1;
			if (n >= 1 && n <= nv) { launcher.selected = n - 1; menu_open(launcher.selected); return; }
		}
	} else typed = -1;
	if (launcher.selected != old || (k >= K_0 && k <= K_9)) {
		list_draw();	// Homestead build 4: every row in one pass each (the scrollbar moves with the selection)
	}
}

void launcher_reset_selection(void) { launcher.selected = 0; typed = -1; }
