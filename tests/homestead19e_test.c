// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdio.h>
#include <string.h>
#include "missed.h"
#include "led.h"

static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); } } while (0)
static uint32_t boundary;
static mc_t call(uint32_t who, int kind)
{
	mc_t e; memset(&e, 0, sizeof e);
	e.src = who; e.dst = kind == MC_GROUP ? 9 : 1000001; e.kind = (uint8_t)kind;
	e.hz = e.tx = 146520000; e.clock = MC_NO_TIME;
	return e;
}
static void begin(const mc_t *e, int dark, int muted)
{
	mc_tick(10, e, boundary, dark, muted);
	mc_tick(600, e, boundary, dark, muted);
}
static void end(void) { boundary++; mc_tick(10, 0, boundary, 0, 0); }
static void wait5(void) { mc_tick(MC_WAIT_MS, 0, boundary, 0, 0); }
static void missed(uint32_t who)
{
	mc_t e = call(who, MC_PRIVATE);
	begin(&e, 0, 0); end(); wait5();
}

int main(void)
{
	mc_reset();
	CHECK(mc_count() == 0 && !mc_unseen(), "starts empty");
	mc_t e = call(1000003, MC_PRIVATE);
	begin(&e, 0, 0);
	CHECK(mc_count() == 0, "active call is not yet missed");
	end();
	mc_tick(4990, 0, boundary, 0, 0);
	CHECK(mc_count() == 0, "waits the full 5 seconds");
	mc_tick(10, 0, boundary, 0, 0);
	CHECK(mc_count() == 1 && mc_unseen() == 1, "unanswered private call is missed");
	CHECK(mc_get(0)->src == 1000003, "caller stored");
	CHECK(mc_wake_take() == 1 && mc_wake_take() == 0, "wake request consumed once");

	mc_clear();
	e = call(1000002, MC_GROUP);
	begin(&e, 0, 0); mc_interact(); end(); wait5();
	CHECK(mc_count() == 0, "key during call answers it");
	begin(&e, 0, 0); end(); mc_tick(3000, 0,  boundary, 0, 0); mc_interact(); wait5();
	CHECK(mc_count() == 0, "key within 5 seconds answers it");
	begin(&e, 0, 0); end(); wait5();
	CHECK(mc_count() == 1 && mc_get(0)->kind == MC_GROUP && mc_get(0)->dst == 9, "unanswered group call stored");

	mc_clear();
	begin(&e, 1, 0); mc_interact(); end(); wait5();
	CHECK(mc_count() == 1, "call received while screen dark is missed");
	begin(&e, 0, 1); mc_interact(); end(); wait5();
	CHECK(mc_count() == 2, "muted call is missed");

	mc_clear();
	e = call(0, MC_FM);
	mc_tick(10, &e, boundary, 0, 0); mc_tick(200, &e, boundary, 0, 0); end(); wait5();
	CHECK(mc_count() == 0, "short FM noise ignored");
	begin(&e, 0, 0); end(); wait5();
	CHECK(mc_count() == 1 && mc_get(0)->kind == MC_FM, "FM activity recorded");

	mc_clear();
	e = call(1000004, MC_CALLME);
	mc_data(&e, 0, 0);
	CHECK(mc_count() == 1 && mc_get(0)->kind == MC_CALLME, "call-me data recorded");

	// consecutive calls from the same caller, separated only by a terminator
	mc_clear();
	e = call(1000005, MC_PRIVATE);
	begin(&e, 0, 0); boundary++; mc_tick(10, &e, boundary, 0, 0);
	mc_tick(600, &e, boundary, 0, 0); end(); wait5();
	CHECK(mc_count() == 2, "consecutive calls are separate");

	mc_clear();
	for (uint32_t i = 1; i <= 7; i++) missed(100 + i);
	CHECK(mc_count() == 5, "ring holds five");
	CHECK(mc_get(0)->src == 107 && mc_get(4)->src == 103, "oldest entries dropped");
	CHECK(!mc_get(-1) && !mc_get(5), "out of range returns none");
	mc_select_newest();
	mc_step(-1); CHECK(mc_selected() == 4, "up wraps to oldest");
	mc_step(1); CHECK(mc_selected() == 0, "down wraps to newest");
	mc_tick(120000, 0, boundary, 0, 0);
	CHECK(mc_age(mc_get(0)) >= 120, "age advances");

	CHECK(mc_led(0, 0) == 1, "unseen calls enable LED");
	CHECK(mc_led(1, 0) == 0, "EMCON suppresses LED");
	CHECK(mc_count() == 5 && mc_unseen() == 5, "EMCON keeps queued calls");
	CHECK(mc_led(0, 1) == 0, "night mode suppresses LED");
	CHECK(mc_led(0, 0) == 1, "LED returns after EMCON");

	// synchronize LED clock to a 60 s boundary is unnecessary: count a full 3 s window
	led_in_t in; memset(&in, 0, sizeof in);
	in.mode = LED_RXTX; in.missed = (uint8_t)mc_led(0, 0); in.lit = 0;
	int g = 0, r = 0, on = 0, edges = 0, prev = 0, red = 0;
	for (int i = 0; i < 600; i++) {
		led_step(&in, 10, &g, &r);
		on += g; red += r;
		if (g && !prev) edges++;
		prev = g;
	}
	CHECK(on >= 58 && on <= 62 && edges >= 4 && edges <= 5 && !red, "two short green flashes every 3 s while dark");
	in.tx = 1; led_step(&in, 10, &g, &r);
	CHECK(r == 1 && g == 0, "TX keeps red LED");
	in.tx = 0; in.rx = 1; led_step(&in, 10, &g, &r);
	CHECK(g == 1 && r == 0, "RX keeps solid green LED");
	in.rx = 0; in.mode = LED_OFF;
	on = 0;
	for (int i = 0; i < 300; i++) { led_step(&in, 10, &g, &r); on += g + r; }
	CHECK(on == 0, "LED Off stays off");

	mc_view(1);
	CHECK(mc_count() == 5 && mc_unseen() == 0 && !mc_led(0, 0), "viewing marks seen and stops LED");
	mc_select_newest(); mc_step(1);
	uint32_t selected = mc_get(mc_selected())->src;
	e = call(999, MC_PRIVATE); mc_data(&e, 0, 0);
	CHECK(mc_get(mc_selected())->src == selected, "new call keeps the viewed selection");
	mc_view(0);

	mc_clear();
	e = call(1000003, MC_PRIVATE);
	begin(&e, 0, 0); mc_replay_changed(1, e.src); mc_tick(10, &e, boundary, 0, 0);
	end(); wait5();
	CHECK(mc_get(0) && (mc_get(0)->flags & MC_REPLAY), "latest recorded call can be replayed");
	mc_replay_changed(1, 1000002);
	CHECK(!(mc_get(0)->flags & MC_REPLAY), "newer recording replaces replay association");
	mc_replay_changed(0, 0);

	begin(&e, 0, 0); end(); mc_view(1);
	CHECK(mc_count() == 2 && !mc_unseen(), "opening list includes a call still in its waiting period");
	mc_view(0);
	mc_clear();
	CHECK(mc_count() == 0 && !mc_led(0, 0), "clear removes all and stops LED");
	begin(&e, 0, 0); mc_clear(); mc_tick(100, &e, boundary, 0, 0); end(); wait5();
	CHECK(mc_count() == 0, "cleared active call does not return");

	printf("homestead19e missed calls: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
