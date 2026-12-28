// 1.8-homestead 6-Panel Visual UI Verification Harness
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "gfx.h"
#include "ui.h"
#include "radio.h"
#include "rf.h"
#include "gps.h"
#include "dmr.h"
#include "farm.h"
#include "crypt.h"
#include "chans.h"
#include "chmode.h"
#include "contacts.h"
#include "settings.h"
#include "board.h"
#include "ui/preferences.h"
#include "ui/home.h"
#include "ui/route.h"
#include "ui/format.h"
#include "ui/farm_view.h"

static uint16_t fb[LCD_W * LCD_H];
static int wx, wy, wx0, wx1, wy0, wy1;
static void put(uint16_t c) {
	if (wx >= 0 && wx < LCD_W && wy >= 0 && wy < LCD_H) fb[wy * LCD_W + wx] = c;
	if (++wx > wx1) { wx = wx0; if (++wy > wy1) wy = wy0; }
}
void disp_init(void) { memset(fb, 0, sizeof fb); }
void disp_window(int x0, int y0, int w, int h) { wx = wx0 = x0; wy = wy0 = y0; wx1 = x0 + w - 1; wy1 = y0 + h - 1; }
void disp_color(color_t c, uint32_t n) { c = gfx_out(c); while (n--) put(c); }
void disp_pixels(const color_t *p, uint32_t n) { while (n--) put(gfx_out(*p++)); }
void disp_brightness(int b) { (void)b; }
void disp_sleep(int s) { (void)s; }
void disp_wake(void) {}
void gps_power(int on) { (void)on; }
void disp_push(const color_t *p, uint32_t n) { while (n--) put(gfx_out(*p++)); }

static void save_rgb(const char *path) {
	FILE *f = fopen(path, "wb"); assert(f);
	for (int i = 0; i < LCD_W * LCD_H; i++) {
		uint16_t c = fb[i];
		uint8_t rgb[3] = { (uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31) };
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

int main(void) {
	settings_load();
	saved.dmr_id = 1000001;
	radio_init();
	ui_init();

	contact_t c2 = { .id = 1000002, .priv = 1, .name = "Unit 2" };
	contact_t c3 = { .id = 1000003, .priv = 1, .name = "Unit 3" };
	contacts_put(-1, &c2);
	contacts_put(-1, &c3);

	gps.fix = 1; gps.used = 10; gps.lat_e5 = 4000000; gps.lon_e5 = -8733720;
	gps.have_time = 1; gps.tod_ok = 1;
	rv.battery = 62; rv.battery_mv = 7520;

	// Seed 1. Voice Replay (270 frames = 5.4s from Radio 2, playing at frame 165)
	farm_replay_rx_start(1000002u, 0);
	for (int i = 0; i < 270; i++) { uint8_t f[9] = { (uint8_t)i, 1, 2, 3, 4, 5, 6, 7, 8 }; farm_replay_rx_frame(f); }
	farm_replay_start();
	for (int i = 0; i < 165; i++) { uint8_t out[9]; farm_replay_next(out); }

	// Seed 2. Battery Sag (7520 -> 6650 mV, WEAK + 1 auto-stepdown)
	farm_batt_set_stepdown(1);
	farm_batt_tx_start(7520);
	int np = 0;
	farm_batt_tx_sample(6650, 500, 2, &np);

	// Seed 3. Fleet Guard (1 UNAUTH + 1 REPLAY)
	farm_guard_set_on(1);
	farm_guard_allow_data(3112345u, 0, 0, 1, -86, 1000);
	farm_guard_allow_data(1000002u, 1, 0xAABB0001u, 1, -82, 2000);
	farm_guard_allow_data(1000002u, 1, 0xAABB0001u, 1, -82, 2500);

	// Seed 4. RFI Watch (RF JAM / RFI -82 dBm for 8.0s)
	farm_rfi_set_on(1);
	for (int i = 0; i < 16; i++) farm_rfi_tick(-82, 0, 1, 500, (uint32_t)(i * 500));

	// Seed 5. Live Homing (Radio 2 at ~0.4 mi NE, 14 mph NE)
	farm_homing_set_iv(30);
	farm_homing_start(1000002u, 0);
	farm_homing_update_pos(1000002u, 4000000, -8733720, 4000430, -8733160, 14, 2, 0);

	// Render 6 panels (enum values: 0=MENU, 18=REPLAY, 19=BATTERY, 20=GUARD, 21=RFI, 22=HOMING)
	int modes[6] = { 0, 18, 19, 20, 21, 22 };
	const char *files[6] = {
		"build/host/panels/p0_menu.rgb",
		"build/host/panels/p1_replay.rgb",
		"build/host/panels/p2_battery.rgb",
		"build/host/panels/p3_guard.rgb",
		"build/host/panels/p4_rfi.rgb",
		"build/host/panels/p5_homing.rgb",
	};
	for (int i = 0; i < 6; i++) {
		memset(fb, 0, sizeof fb);
		farm_ui_open_mode(modes[i]);
		save_rgb(files[i]);
	}
	printf("test_j14_ui: rendered 6 panels cleanly\n");
	return 0;
}
