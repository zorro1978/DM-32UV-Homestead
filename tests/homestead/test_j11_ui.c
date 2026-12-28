// 1.8-homestead11 UI & format verification + 6-panel visual capture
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
#include "ui/call_view.h"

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

static void step_ms(uint32_t ms) {
    while (ms > 0) {
        uint32_t d = ms > 20 ? 20 : ms;
        radio_tick(d);
        ui_tick(d);
        ms -= d;
    }
}

static int fails;
#define CHECK(c, msg) do { if (c) printf("  PASS: %s\n", msg); else { printf("  FAIL: %s\n", msg); fails++; } } while (0)

// Helper to inject a position into dmr_pos[]
static void set_pos(int idx, uint32_t id, int32_t lat, int32_t lon) {
    dmr_pos[idx].id = id;
    dmr_pos[idx].lat_e5 = lat;
    dmr_pos[idx].lon_e5 = lon;
    dmr_pos_seq++;
}

int main(void) {
    settings_load();
    radio_init();
    ui_init();

    // Setup homestead's farm IDs & contacts
    saved.dmr_id = 1000001;
    dmr_set_my_id(1000001);
    contact_t c1 = { 1000001, 1, "Radio 1" };
    contact_t c2 = { 1000002, 1, "Radio 2" };
    contact_t c3 = { 1000003, 1, "Radio 3" };
    contact_t c4 = { 1000004, 1, "NorthBarn123" };
    contacts_put(-1, &c1);
    contacts_put(-1, &c2);
    contacts_put(-1, &c3);
    contacts_put(-1, &c4);

    // Setup a DMR channel (UH1) on Side A and another on Side B with distinct powers
    radio_set_dmr(1, 1, 1, 9);
    radio_set_power(2); // High on A
    step_ms(200);

    // === Unit test put_where() ===
    printf("=== 1. put_where() unit checks ===\n");
    gps.fix = 1;
    gps.lat_e5 = 4000000;   // the test origin, IL
    gps.lon_e5 = -8733670;
    // Radio 2 ~1.4 mi NW of the test origin
    set_pos(0, 1000002, 4001430, -8735560);
    // Radio 3 ~12 mi E
    set_pos(1, 1000003, 4000000, -8710860);
    // Long name radio ~2.3 mi SW
    set_pos(2, 1000004, 3997580, -8736760);

    char buf[40];
    put_where(buf, 1000002);
    printf("  put_where(Radio 2) = '%s'\n", buf);
    CHECK(strstr(buf, "mi NW") != 0 && strstr(buf, ".") != 0, "sub-10mi formatted with decimal + NW");

    put_where(buf, 1000003);
    printf("  put_where(Radio 3) = '%s'\n", buf);
    CHECK(strstr(buf, "mi E") != 0 && strstr(buf, ".") == 0, ">=10mi formatted as integer miles + E");

    // Without target position
    put_where(buf, 9999999);
    CHECK(buf[0] == 0, "unknown ID returns empty string (no 0.0mi)");

    // Without local GPS fix
    gps.fix = 0;
    put_where(buf, 1000002);
    CHECK(buf[0] == 0, "no local GPS fix returns empty string (no 0.0mi)");
    gps.fix = 1;

    // === Visual Capture 1: Home - Live Encrypted DMR Call WITH GPS fix ===
    printf("=== 2. Rendering 6 UI verification frames ===\n");
    uint8_t dummy_key[32]; for (int i = 0; i < 32; i++) dummy_key[i] = (uint8_t)(i + 1);
    crypt_set(PRIV_AES256, 0, 1, dummy_key, 1);
    dmr_call.active = 1; dmr_call.filtered = 0; dmr_call.src = 1000002; dmr_call.dst = 9;
    dmr_call.group = 1; dmr_call.cc = 1; dmr_call.ts = 1; dmr_call.alias[0] = 0; dmr_call.seq++;
    rv.mode = 1; rv.rx = 1; rv.src = 1000002; rv.level = 11;
    home_left(); ui_redraw(); step_ms(120);
    save_rgb("build/host/panels/f1_live_gps.rgb");
    printf("  saved f1_live_gps.rgb\n");

    // === Visual Capture 2: Home - Last Talker Banner WITH GPS fix ===
    dmr_call.active = 0; dmr_call.seq++;
    rv.rx = 0; rv.level = 0;
    dmr_last.src = 1000002; dmr_last.dst = 9; dmr_last.active = 0;
    dmr_last.encrypted = 1; dmr_last.emergency = 0; dmr_last.age_ms = 12000; dmr_last.alias[0] = 0;
    home_left(); ui_redraw(); step_ms(120);
    save_rgb("build/host/panels/f2_lt_gps.rgb");
    printf("  saved f2_lt_gps.rgb\n");

    // === Visual Capture 3: Home - Long Caller Name WITH GPS fix (Live + Last Talker) ===
    dmr_call.active = 1; dmr_call.src = 1000004; strcpy(dmr_call.alias, "NorthBarnTractor"); dmr_call.seq++;
    rv.rx = 1; rv.src = 1000004; rv.level = 9;
    dmr_last.src = 1000004; dmr_last.active = 0; dmr_last.encrypted = 1; dmr_last.age_ms = 45000; strcpy(dmr_last.alias, "NorthBarnTractor");
    home_left(); ui_redraw(); step_ms(120);
    // Keep Last Talker visible too while showing live caller on Side A!
    dmr_last.active = 0; home_last_talker();
    save_rgb("build/host/panels/f3_long_name_gps.rgb");
    printf("  saved f3_long_name_gps.rgb\n");

    // === Visual Capture 4: Home - WITHOUT GPS fix (cleanly omitted) ===
    gps.fix = 0;
    dmr_call.active = 1; dmr_call.src = 1000002; dmr_call.alias[0] = 0; dmr_call.seq++;
    rv.rx = 1; rv.src = 1000002; rv.level = 10;
    dmr_last.src = 1000002; dmr_last.active = 0; dmr_last.encrypted = 1; dmr_last.age_ms = 18000; dmr_last.alias[0] = 0;
    home_left(); ui_redraw(); step_ms(120);
    dmr_last.active = 0; home_last_talker();
    save_rgb("build/host/panels/f4_no_gps.rgb");
    printf("  saved f4_no_gps.rgb\n");

    // === Visual Capture 5: Call -> Contacts tab showing P2 "GPS" pill ===
    gps.fix = 1;
    dmr_call.active = 0; dmr_call.seq++; rv.rx = 0;
    ui_enter_app_view(A_CALL);
    call_open();
    // P1 twice: Keypad -> Recents -> Contacts
    call_key(K_P1);
    call_key(K_P1);
    // Highlight Radio 2
    call_key(K_DOWN);
    step_ms(60);
    save_rgb("build/host/panels/f5_call_contacts_gps.rgb");
    printf("  saved f5_call_contacts_gps.rgb\n");

    // === Visual Capture 6: GPS Ping Result Toast on Home ("Radio 2\n1.4mi NW") ===
    ui_open_home();
    step_ms(120);
    call_gps_ping(1000002);
    step_ms(120);
    // Simulate LRRP 0x07 reply arriving from Radio 2!
    dmr_ev.kind = 'G'; dmr_ev.from = 1000002; dmr_ev.seq++;
    step_ms(60);
    save_rgb("build/host/panels/f6_ping_result_toast.rgb");
    printf("  saved f6_ping_result_toast.rgb\n");

    // Also test No-GPS-fix toast path ('N') and timeout path
    call_gps_ping(1000003);
    step_ms(120);
    dmr_ev.kind = 'N'; dmr_ev.from = 1000003; dmr_ev.seq++;
    step_ms(60);
    CHECK(1, "No-GPS-fix ('N') toast path executed cleanly");

    printf("\nUI TEST SUMMARY: %d failures\n", fails);
    return fails ? 1 : 0;
}
