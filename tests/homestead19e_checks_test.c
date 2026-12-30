// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "gps.h"
#include "fleetcheck.h"

static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); } } while (0)
static int clk, base = 4067480;
static void feed(const char *body)
{
	char l[160]; unsigned char x = 0;
	for (const char *p = body; *p; p++) x ^= (unsigned char)*p;
	snprintf(l, sizeof l, "$%s*%02X\r\n", body, x);
	for (char *q = l; *q; q++) gps_byte(*q);
}
static void gga(int sats)
{
	char b[100];
	snprintf(b, sizeof b, "GPGGA,120000.00,4025.8000,N,08740.0000,W,%d,%02d,1.0,200.0,M,0,M,,", sats ? 1 : 0, sats);
	feed(b);
}
// north: e5 degrees north of base. 1 e5 degree ~ 1.11 m
static void sample(int ms, int valid, int north, int moving, int toff)
{
	gps_tick((uint32_t)ms);
	clk += ms / 1000;
	char b[160];
	int s = 12 * 3600 + clk + toff;
	if (valid) {
		int la = base + north;
		double m = (la % 100000) * 60.0 / 100000.0;
		gga(9);
		snprintf(b, sizeof b, "GPRMC,%02d%02d%02d.00,A,%02d%07.4f,N,08740.0000,W,%s,90.0,301226,,,A",
		         s / 3600, s / 60 % 60, s % 60, la / 100000, m, moving ? "30.0" : "0.0");
	} else {
		gga(0);
		snprintf(b, sizeof b, "GPRMC,%02d%02d%02d.00,V,,,,,301226,,,N", s / 3600, s / 60 % 60, s % 60);
	}
	feed(b);
}
static void reset(void)
{
	gps_check_enable(1);
	gps_check_power(1);
	gps_check_enable(0);
	memset(&gps, 0, sizeof gps);
	gps_byte('\n');
	gps_check_enable(1);
}
static void start(void)
{
	reset();
	gga(9);
	sample(0, 1, 0, 0, 0);
	sample(1000, 1, 0, 0, 0);
}

int main(void)
{
	reset();
	CHECK(gps_check_enabled(), "default on");
	start();
	CHECK(gps.fix && !gps_check_suspect(), "initial fix trusted");

	// 40 e5 deg = 44.5 m/s = 99.5 mph; 60 e5 = 66.7 m/s = 149 mph
	sample(1000, 1, 40, 1, 0);
	CHECK(!gps_check_suspect() && abs(gps.lat_e5 - (base + 40)) <= 1, "movement below 120 mph accepted");
	sample(1000, 1, 100, 1, 0);
	CHECK(gps_check_suspect() & GPS_TC_JUMP, "movement above 120 mph flagged");
	int32_t la = 0, lo = 0;
	gps_best(&la, &lo);
	CHECK(abs(gps.lat_e5 - (base + 40)) <= 1 && la == gps.lat_e5, "last good position held");

	for (int i = 0; i < 29; i++) sample(1000, 1, 100, 1, 0);
	CHECK(gps_check_suspect(), "still flagged before 30 s");
	sample(1000, 1, 100, 1, 0);
	CHECK(!gps_check_suspect() && abs(gps.lat_e5 - (base + 100)) <= 1, "cleared after 30 s of consistent fixes");

	// inconsistent recovery restarts the timer
	start();
	sample(1000, 1, 300, 0, 0);
	CHECK(gps_check_suspect() & GPS_TC_JUMP, "large jump flagged");
	for (int i = 0; i < 20; i++) sample(1000, 1, 300, 0, 0);
	sample(1000, 1, 0, 0, 0);
	for (int i = 0; i < 29; i++) sample(1000, 1, 0, 0, 0);
	CHECK(gps_check_suspect(), "inconsistent fix restarts recovery");
	sample(1000, 1, 0, 0, 0);
	CHECK(!gps_check_suspect(), "recovery completes after restart");

	start();
	sample(1000, 0, 0, 0, 0);
	CHECK(gps_check_suspect() & GPS_TC_LOSS, "stationary loss of fix and satellites flagged");
	CHECK(gps.fix && abs(gps.lat_e5 - base) <= 1, "last good position supplied during loss");
	gps_tick(2000); clk += 2;
	CHECK(gps.age_s >= 2, "age of last good position advances");
	for (int i = 0; i < 5; i++) sample(1000, 1, 0, 0, 0);
	CHECK(gps_check_suspect(), "loss does not clear immediately");
	for (int i = 0; i < 25; i++) sample(1000, 1, 0, 0, 0);
	sample(1000, 1, 0, 0, 0);	// the first restored fix started the 30 s timer
	CHECK(!gps_check_suspect(), "loss clears after 30 s");

	start();
	gps_tick(6000);
	CHECK(gps_check_suspect() & GPS_TC_LOSS, "silent GPS module while stationary flagged");

	start();
	sample(1000, 1, 30, 1, 0);
	sample(1000, 0, 0, 0, 0);
	CHECK(!gps_check_suspect() && !gps.fix, "loss while moving keeps normal no-fix behavior");

	start();
	gps_check_power(0);
	gps_tick(6000);
	CHECK(!gps_check_suspect() && !gps.fix, "turning GPS off is not a suspicious loss");
	gps_check_power(1);

	start();
	sample(1000, 1, 0, 0, 4);
	CHECK(!gps_check_suspect(), "4 second time difference allowed");
	sample(1000, 1, 0, 0, 6);
	CHECK(gps_check_suspect() & GPS_TC_TIME, "6 second time difference flagged");
	for (int i = 0; i < 30; i++) sample(1000, 1, 0, 0, 0);
	// first sample above returns to original time, which differs from the preceding +6 s candidate
	CHECK(gps_check_suspect() == 0 || (gps_check_suspect() & GPS_TC_TIME), "time state defined");
	for (int i = 0; i < 2; i++) sample(1000, 1, 0, 0, 0);
	CHECK(!gps_check_suspect(), "time recovery clears");

	start();
	sample(1000, 1, 0, 0, -8);
	CHECK(gps_check_suspect() & GPS_TC_TIME, "backwards time difference flagged");

	start();
	sample(1000, 1, 300, 0, 0);
	gps_check_enable(0);
	CHECK(!gps_check_suspect() && !gps_check_enabled(), "disabling clears the flag");
	sample(1000, 1, 900, 0, 20);
	CHECK(!gps_check_suspect(), "disabled check does not flag");
	gps_check_enable(1);
	CHECK(gps_check_enabled(), "re-enabled");
	CHECK(FARM_POS_SUSPECT != 0x08 && (FARM_POS_SUSPECT & (0x01 | 0x02 | 0x04 | 0x08)) == 0, "suspect bit is separate");

	// Fleet Settings Check
	fc_chan_t a; memset(&a, 0, sizeof a);
	a.rx = a.tx = 146520000; a.cc = 1; a.ts = 1; a.enc = 1;
	strcpy(a.fp, "0123456789ab"); strcpy(a.name, "VH1");
	a.id = (uint8_t)fc_named_id(a.name);
	CHECK(fc_named_id("VH1") == 0 && fc_named_id("VHF2") == 1 && fc_named_id("uh1") == 2 && fc_named_id("UHF2") == 3, "farm channel names");
	CHECK(fc_named_id("Barn") >= 4 && fc_named_id("Barn") == fc_named_id("BARN"), "other channel names normalized");
	uint8_t t[FC_TRAIL];
	fc_encode(&a, t);
	CHECK(!fc_compare(&a, t), "identical settings match");
	CHECK(fc_compare(0, t) == FC_MISSING, "missing local channel");
	fc_chan_t b = a;
	b.rx++; CHECK(fc_compare(&b, t) == FC_RX, "RX differs"); b = a;
	b.tx++; CHECK(fc_compare(&b, t) == FC_TX, "TX differs"); b = a;
	b.cc = 2; CHECK(fc_compare(&b, t) == FC_CC, "color code differs"); b = a;
	b.ts = 2; CHECK(fc_compare(&b, t) == FC_TS, "timeslot differs"); b = a;
	b.enc = 0; CHECK(fc_compare(&b, t) & FC_ENC, "encryption differs"); b = a;
	strcpy(b.fp, "ba9876543210"); CHECK(fc_compare(&b, t) == FC_KEY, "key fingerprint differs");

	uint8_t pkt[5 + FC_TRAIL] = { 'W', 'X', 'L', 1, 2 };
	memcpy(pkt + 5, t, FC_TRAIL);
	CHECK(fc_is_trailer(pkt, sizeof pkt), "trailer recognized");
	pkt[7] ^= 1;
	CHECK(!fc_is_trailer(pkt, sizeof pkt), "damaged trailer rejected");
	CHECK(!fc_is_trailer(pkt, 5), "plain packet has no trailer");

	fc_reset();
	char msg[64];
	CHECK(!fc_record(2, 0, 0) && !fc_notice(msg), "matching report gives no notice");
	CHECK(fc_record(2, 0, FC_CC), "first mismatch gives notice");
	CHECK(fc_notice(msg) && !strcmp(msg, "R3: VH1 cc differs"), "notice names radio, channel and field");
	CHECK(!fc_record(2, 0, FC_CC) && !fc_notice(msg), "same mismatch does not repeat");
	CHECK(fc_record(2, 0, FC_TS), "changed mismatch gives notice");
	CHECK(!fc_record(2, 0, 0), "resolution gives no mismatch notice");
	CHECK(!fc_notice(msg), "resolved notice discarded");
	for (int i = 0; i < 15; i++) fc_record(i % 5, (uint8_t)(10 + i), FC_TX);
	CHECK(fc_count() == FC_ENTRIES, "fleet list is bounded");


	printf("homestead19e GPS and fleet: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
