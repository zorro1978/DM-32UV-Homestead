// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32 GPS: an NMEA reader for RMC, GGA, GSA and GSV from any constellation (GP, GL, GB/BD, GA, GQ, GN).
// APRS+ changes: Copyright (C) 2026 Manuel - EA7JRS
//  - GSA: 2D / 3D, PDOP / HDOP and the satellites that are part of the fix; GGA: fix quality and HDOP
//  - the fix expires when the module stops sending it (it stayed for ever), and the last position keeps its age
//  - satellites kept one by one with a life of a few seconds: the list no longer depends on GPGSV opening the cycle
//    (a module with no GPS satellites in its GSV never cleared it), and the same satellite on two signals counts once
//  - the altitude only from a 3D fix; standing still, no speed and the course of the last movement (GPS wander)
#include "gps.h"
#include "mini.h"

gps_t gps;
uint32_t gps_zone_seq;
static uint8_t gps_zone_raw_valid;

static char line[96];
static int len;
static uint16_t upend[24], usedl[24];	// satellites in the fix (system << 8 | number): this cycle's GSA, and the last whole cycle
static uint8_t nupend, nusedl;
static uint32_t rmc_ms, quiet_ms, age_ms, clk_ms, clk_age_ms;
static void fix_kept(void); static uint32_t fix_ms;	// (EA7JRS: below)
#define SAT_TTL 6		// cycles (RMC) a satellite stays without being seen again

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// field i of the sentence (0 = the talker and type), copied into out
static int field(const char *s, int i, char *out, int n)
{
	while (i && *s) { if (*s++ == ',') i--; }
	int k = 0;
	while (*s && *s != ',' && *s != '*' && k < n - 1) out[k++] = *s++;
	out[k] = 0;
	return k;
}

static int32_t num(const char *s, int *frac_digits)	// "123.45" -> 12345, 2
{
	int64_t v = 0; int neg = 0, f = -1;
	if (*s == '-') { neg = 1; s++; }
	for (; *s; s++) {
		if (*s == '.') { if (f < 0) f = 0; continue; }
		if (*s < '0' || *s > '9') break;
		if (v <= 999999999LL) {
			v = v * 10 + (*s - '0');
			if (f >= 0) f++;
		} else if (f < 0) {
			v = 2147483647LL;
		}
	}
	if (frac_digits) *frac_digits = f < 0 ? 0 : f;
	if (v > 2147483647LL) v = 2147483647LL;
	return neg ? (int32_t)-v : (int32_t)v;
}

static int32_t scale(const char *s, int digits)	// a decimal number times 10^digits
{
	int f;
	int64_t v = num(s, &f);
	while (f < digits) {
		if (v > 214748364LL) { v = 2147483647LL; break; }
		if (v < -214748364LL) { v = -2147483647LL; break; }
		v *= 10; f++;
	}
	while (f > digits) { v /= 10; f--; }
	return (int32_t)v;
}

// "4042.1234" and "N" -> degrees x 100000
static int32_t coord(const char *s, const char *hemi, int deg_digits)
{
	if (!*s) return 0;
	int32_t d = 0;
	int i = 0;
	for (; i < deg_digits && s[i]; i++) {
		if (s[i] < '0' || s[i] > '9') return 0;
		d = d * 10 + (s[i] - '0');
	}
	if (i < deg_digits) return 0;
	int32_t min_e5 = scale(s + deg_digits, 5);		// minutes x 100000
	int32_t v = d * 100000 + min_e5 / 60;
	return (*hemi == 'S' || *hemi == 'W') ? -v : v;
}

// Strict coordinate-field check for local geofences only; legacy GPS behavior unchanged.
static int geo_coord_ok(const char *s,const char *hemi,int d,int max)
{
 if(!s||!hemi||!hemi[0]||hemi[1]||(d==2?(hemi[0]!='N'&&hemi[0]!='S'):(hemi[0]!='E'&&hemi[0]!='W')))return 0;
 int deg=0,mins=0;for(int i=0;i<d+2;i++){if(s[i]<'0'||s[i]>'9')return 0;if(i<d)deg=deg*10+s[i]-'0';else mins=mins*10+s[i]-'0';}
 if(deg>max||mins>=60||s[d+2]!='.')return 0;
 const char *p=s+d+3;if(!*p)return 0;
 for(;*p;p++)if(*p<'0'||*p>'9'||(deg==max&&*p!='0'))return 0;
 return deg<max||mins==0;
}

static int nfields(const char *s) { int n = 0; for (; *s && *s != '*'; s++) if (*s == ',') n++; return n; }

static uint8_t sys_of(char talker, int prn, int sysid)
{
	static const uint8_t by_id[6] = { 4, 0, 1, 3, 2, 4 };	// NMEA 4.10 system ID: 1 GPS, 2 GLONASS, 3 Galileo, 4 BeiDou, 5 QZSS
	if (sysid >= 1 && sysid <= 5) return by_id[sysid];
	switch (talker) {
	case 'P': return prn >= 33 && prn <= 64 ? 4 : 0;	// (SBAS comes as GP 33..64)
	case 'L': return 1;
	case 'B': case 'D': return 2;
	case 'A': return 3;
	case 'N': return prn >= 65 && prn <= 96 ? 1 : prn >= 1 && prn <= 32 ? 0 : 4;
	}
	return 4;
}

static void mark_used(void)
{
	for (int i = 0; i < gps.nsat; i++) {
		gps_sat_t *s = &gps.sat[i];
		s->sys &= 7;
		for (int k = 0; k < nusedl; k++) if (usedl[k] == (uint16_t)(s->sys << 8 | s->prn)) { s->sys |= GPS_SAT_USED; break; }
	}
}

static void sat_seen(uint8_t sys, int prn, int el, int az, int snr)
{
	gps_sat_t *s = 0;
	for (int i = 0; i < gps.nsat; i++) if (GPS_SYS(&gps.sat[i]) == sys && gps.sat[i].prn == prn) { s = &gps.sat[i]; break; }
	if (s) { if (s->ttl == SAT_TTL && s->snr > snr) snr = s->snr; }	// seen already this cycle on another signal: the stronger
	else if (gps.nsat < GPS_MAX_SATS) s = &gps.sat[gps.nsat++];
	else if (snr) { for (int i = 0; i < gps.nsat; i++) if (!gps.sat[i].snr) { s = &gps.sat[i]; break; } }	// full: a heard one before a silent one
	if (!s) return;
	s->sys = (uint8_t)(sys | (s->prn == prn ? s->sys & GPS_SAT_USED : 0));
	s->prn = (uint8_t)prn; s->elev = (uint8_t)(el < 0 ? 0 : el > 90 ? 90 : el); s->az = (uint16_t)(az < 0 ? 0 : az % 360); s->snr = (uint8_t)(snr < 0 ? 0 : snr > 99 ? 99 : snr); s->ttl = SAT_TTL;
	gps.in_view = gps.nsat;
}

static void cycle(void)		// once a second, with RMC: the fix's satellites of the whole cycle, and the old ones out
{
	if (nupend || gps.mode == 1) { memcpy(usedl, upend, sizeof usedl); nusedl = nupend; }
	nupend = 0;
	int n = 0;
	for (int i = 0; i < gps.nsat; i++) if (gps.sat[i].ttl && --gps.sat[i].ttl) gps.sat[n++] = gps.sat[i];
	gps.nsat = gps.in_view = (uint8_t)n;
	mark_used();
}

// ---- 1.8-homestead19e: GPS Truth Check ----
static void fix_kept(void);
static int month_days(int year, int month);
static void dxy(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2, int32_t *dx, int32_t *dy);
static uint32_t dist_dm(int32_t dx, int32_t dy);

static int32_t lp_la, lp_lo; static uint8_t lp_ok;
static int64_t av_sla, av_slo;
static struct {
	int32_t lat, lon, alt, c_lat, c_lon, c_off;
	uint32_t good_ms, c_ms, ref_s, last_utc;
	uint16_t rec_ms, ref_ms, speed, course;
	uint8_t have, raw_fix, suspect, disabled, cand, synced, sats, alt_ok, off, zero_sats;
} gt;

static uint32_t gt_utc(void)
{
	if (!gps.have_time || gps.month < 1 || gps.month > 12 || gps.day < 1 || gps.day > 31 ||
	    gps.hour > 23 || gps.minute > 59 || gps.second > 59) return 0;
	uint32_t d = 0;
	for (int y = 0; y < gps.year; y++) d += (y % 4 == 0) ? 366 : 365;
	for (int m = 1; m < gps.month; m++) d += (uint32_t)month_days(2000 + gps.year, m);
	d += gps.day - 1;
	return ((d * 24 + gps.hour) * 60 + gps.minute) * 60 + gps.second;
}

static int gt_jump(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2, uint32_t ms)
{
	int32_t dx, dy;
	dxy(la1, lo1, la2, lo2, &dx, &dy);
	// longitude across the date line
	int32_t dl = lo2 - lo1;
	if (dl > 18000000 || dl < -18000000) {
		int32_t alt = dl > 0 ? dl - 36000000 : dl + 36000000;
		dxy(la1, 0, la2, alt, &dx, &dy);
	}
	uint32_t d = dist_dm(dx, dy);
	// 120 mph = 536.448 dm/s. Compare in hundredths: d * 100000 > ms * 53644.8
	return (uint64_t)d * 1000000u > (uint64_t)ms * 536448u;
}

static int32_t gt_offset(uint32_t utc)
{
	int64_t d = (int64_t)utc * 1000 - ((int64_t)gt.ref_s * 1000 + gt.ref_ms);
	if (d > 2000000000LL) return 2000000000;
	if (d < -2000000000LL) return -2000000000;
	return (int32_t)d;
}

static void gt_hold(void)
{
	gps.lat_e5 = gt.lat; gps.lon_e5 = gt.lon;
	gps.alt_dm = gt.alt; gps.alt_ok = gt.alt_ok;
	gps.speed_kmh10 = 0;
	gps.course10 = gt.course;
	gps.fix = 1; gps.had_fix = 1;
}

static void gt_trip(uint8_t why)
{
	gt.suspect |= why;
	gt.cand = 0; gt.rec_ms = 0;
}

static void gt_loss(void)
{
	int was = gt.raw_fix;
	gt.raw_fix = 0;
	if (gt.disabled || !gt.have) return;
	if (was && !gt.off && gt.sats && !gt.speed) gt_trip(GPS_TC_LOSS);
	if (gt.suspect) { gt.cand = 0; gt.rec_ms = 0; gt_hold(); }
}

static void gt_save(void)
{
	gt.lat = gps.lat_e5; gt.lon = gps.lon_e5; gt.alt = gps.alt_dm;
	gt.alt_ok = gps.alt_ok; gt.speed = gps.speed_kmh10; gt.course = gps.course10;
	gt.good_ms = 0; gt.have = 1;
	gt.sats = (uint8_t)((gps.used || gps.nsat) ? 1 : 0);
}

int gps_check_suspect(void) { return gt.disabled ? 0 : gt.suspect; }
int gps_check_enabled(void) { return !gt.disabled; }
void gps_check_enable(int on)
{
	on = on != 0;
	if (on == !gt.disabled) return;
	uint8_t raw = gt.raw_fix, off = gt.off;
	memset(&gt, 0, sizeof gt);
	gt.disabled = (uint8_t)!on; gt.raw_fix = raw; gt.off = off;
	if (!on) gps.fix = raw;
}
void gps_check_power(int on) { gt.off = (uint8_t)!on; }

static void parse(void)
{
	// checksum
	char *star = 0;
	uint8_t x = 0;
	for (char *p = line + 1; *p; p++) { if (*p == '*') { star = p; break; } x ^= (uint8_t)*p; }
	if (!star || (star - line) < 6 || hexv(star[1]) < 0 || hexv(star[2]) < 0 || x != (hexv(star[1]) << 4 | hexv(star[2]))) { gps.bad++; return; }
	gps.sentences++;
	quiet_ms = 0;
	const char *type = line + 3;	// after "$GP"
	char f[16], g[8];
	if (!memcmp(type, "RMC", 3)) {
		rmc_ms = 0;
		// the time, only with a date that can be one (a module that has neither yet counts from 1980, or sends nothing):
		// then it sets the clock, which runs by itself between sentences and after the last one (gps_tick)
		char d[8];
		field(line, 1, f, sizeof f);
		field(line, 9, d, sizeof d);
		int tc_time = 0;
		if (strlen(f) >= 6 && strlen(d) == 6) {
			int yy = (d[4] - '0') * 10 + d[5] - '0';
			if (yy >= 24 && yy < 80) {
				gps.hour = (uint8_t)((f[0] - '0') * 10 + f[1] - '0');
				gps.minute = (uint8_t)((f[2] - '0') * 10 + f[3] - '0');
				gps.second = (uint8_t)((f[4] - '0') * 10 + f[5] - '0');
				gps.day = (uint8_t)((d[0] - '0') * 10 + d[1] - '0');
				gps.month = (uint8_t)((d[2] - '0') * 10 + d[3] - '0');
				gps.year = (uint8_t)yy;
				gps.have_time = gps.tod_ok = 1; gps.time_src = GPS_TIME_GPS; gps.time_age_s = 0; clk_ms = 0; clk_age_ms = 0;
				tc_time = 1;
			}
		}
		field(line, 2, g, sizeof g);
		field(line, 3, f, sizeof f);
		gps.fix = g[0] == 'A' && f[0];
		gps_zone_raw_valid=0;
		if (gps.fix) {
			field(line, 4, g, sizeof g); int zone_coords=geo_coord_ok(f,g,2,85); gps.lat_e5 = coord(f, g, 2);
			field(line, 5, f, sizeof f); field(line, 6, g, sizeof g); zone_coords=zone_coords&&geo_coord_ok(f,g,3,180); gps.lon_e5 = coord(f, g, 3);
			field(line, 7, f, sizeof f);
			int64_t vs = (int64_t)scale(f, 1) * 1852 / 1000;	// knots -> km/h
			uint16_t v = (uint16_t)(vs < 0 ? 0 : vs > 65535 ? 65535 : vs);
			if (v < 15) v = 0;					// under 1.5 km/h: standing still
			gps.speed_kmh10 = v;
			if (v && field(line, 8, f, sizeof f)) { gps.course10 = (uint16_t)scale(f, 1); gps.have_course = 1; }	// (stopped: the course it had)
			gps.had_fix = 1;
			uint32_t tc_prev_age = gps.age_s, tc_prev_age_ms = age_ms;
			gps.age_s = 0; age_ms = 0;
			gt.raw_fix = 1;
			int tc_hold = 0;
			if (!gt.disabled) {
				uint32_t utc = tc_time ? gt_utc() : 0;
				int32_t toff = utc && gt.synced ? gt_offset(utc) : 0;
				int tbad = toff > 5000 || toff < -5000;
				uint32_t interval = gt.good_ms;
				// queued sentences can be read in one pass: use the GPS interval only to bridge such a short gap
				if (utc && gt.last_utc && utc > gt.last_utc && utc - gt.last_utc <= 1 && interval < 1000 && !tbad)
					interval = (utc - gt.last_utc) * 1000u;
				int pbad = gt.have && gt_jump(gt.lat, gt.lon, gps.lat_e5, gps.lon_e5, interval);
				if (utc) gt.last_utc = utc;
				if (!gt.suspect) {
					if (pbad) gt_trip(GPS_TC_JUMP);
					if (tbad) gt_trip(GPS_TC_TIME);
					if (gt.suspect) {
						gt.cand = 1; gt.c_lat = gps.lat_e5; gt.c_lon = gps.lon_e5; gt.c_ms = 0; gt.c_off = toff; gt.rec_ms = 0;
					}
				} else {
					if (!gt.zero_sats) {
						int64_t od = (int64_t)toff - gt.c_off;
						int consistent = gt.cand && !gt_jump(gt.c_lat, gt.c_lon, gps.lat_e5, gps.lon_e5, gt.c_ms ? gt.c_ms : 0);
						if (gt.cand && !consistent && gt.c_ms < 1000 && interval >= 1000)
							consistent = !gt_jump(gt.c_lat, gt.c_lon, gps.lat_e5, gps.lon_e5, 1000);
						if (consistent && (od > 2000 || od < -2000)) consistent = 0;
						if (gt.cand && consistent && gt.rec_ms >= 30000) {
							gt.suspect = 0; gt.cand = 0; gt.rec_ms = 0;
							if (utc) { gt.ref_s = utc; gt.ref_ms = 0; gt.synced = 1; }
							// the recovered fix is the new baseline for the older smoothing filter
							lp_ok = 0; av_sla = av_slo = 0; gps.avg_n = 0;
						} else {
							if (!consistent) gt.rec_ms = 0;
							gt.cand = 1; gt.c_lat = gps.lat_e5; gt.c_lon = gps.lon_e5; gt.c_ms = 0; gt.c_off = toff;
						}
					} else { gt.cand = 0; gt.rec_ms = 0; }
				}
				if (!gt.synced && utc && !gt.suspect) { gt.ref_s = utc; gt.ref_ms = 0; gt.synced = 1; }
				tc_hold = gt.suspect != 0;
			}
			if (tc_hold) { gt_hold(); gps.age_s = tc_prev_age; age_ms = tc_prev_age_ms; }
			else {
				uint16_t prior_jumps=gps.jumps;
				fix_kept();	// (EA7JRS: a jump left out, the heading, the average)
				if(zone_coords&&gps.jumps==prior_jumps&&!gt.off&&gps.lat_e5>=-8500000&&gps.lat_e5<=8500000&&gps.lon_e5>=-18000000&&gps.lon_e5<=18000000){gps_zone_raw_valid=1;gps_zone_seq++;}
				if (!gt.disabled) gt_save();
			}
		} else {
			gps.speed_kmh10 = 0; gps.alt_ok = 0;
			gt_loss();
		}
		cycle();
	} else if (!memcmp(type, "GGA", 3)) {
		field(line, 6, f, sizeof f); gps.quality = (uint8_t)num(f, 0);
		field(line, 7, f, sizeof f); gps.used = (uint8_t)num(f, 0);
		gt.zero_sats = (uint8_t)(f[0] && !gps.used);
		if (!gt.disabled && gt.have && gt.zero_sats && gt.sats && !gt.speed && !gt.off && (gt.raw_fix || gt.suspect)) {
			if (!(gt.suspect & GPS_TC_LOSS)) gt_trip(GPS_TC_LOSS);
		}
		if (gt.suspect && !gt.disabled) {
			if (gt.zero_sats) { gt.cand = 0; gt.rec_ms = 0; }
			gt_hold();
		}
		if (field(line, 8, f, sizeof f)) gps.hdop10 = (uint16_t)scale(f, 1);
		if (gps.quality && gps.mode != 2 && field(line, 9, f, sizeof f)) { gps.alt_dm = scale(f, 1); gps.alt_ok = 1; }
		else if (!gps.quality || gps.mode == 2) gps.alt_ok = 0;	// a 2D fix has no altitude of its own
		if (gt.suspect && !gt.disabled) gt_hold();
		else if (!gt.disabled && gt.have && gps.used) gt.sats = 1;
	} else if (!memcmp(type, "GSA", 3)) {
		int nf = nfields(line), sysid = 0;
		field(line, 2, f, sizeof f); gps.mode = (uint8_t)num(f, 0);
		if (gps.mode < 1 || gps.mode > 3) gps.mode = 0;
		if (field(line, 15, f, sizeof f)) gps.pdop10 = (uint16_t)scale(f, 1);
		if (field(line, 16, f, sizeof f)) gps.hdop10 = (uint16_t)scale(f, 1);
		if (nf >= 18 && field(line, 18, f, sizeof f)) sysid = (int)num(f, 0);
		for (int k = 3; k <= 14; k++) {
			if (!field(line, k, f, sizeof f)) continue;
			int prn = (int)num(f, 0);
			if (prn > 0 && prn < 256 && nupend < 24) upend[nupend++] = (uint16_t)(sys_of(line[2], prn, sysid) << 8 | prn);
		}
	} else if (!memcmp(type, "GSV", 3)) {
		int nf = nfields(line);
		int blocks = (nf - 3) / 4;			// (NMEA 4.10 adds a signal ID after the satellites)
		for (int k = 0; k < blocks && k < 4; k++) {
			char prn[6], el[6], az[6], snr[6];
			if (!field(line, 4 + k * 4, prn, sizeof prn)) continue;
			field(line, 5 + k * 4, el, sizeof el);
			field(line, 6 + k * 4, az, sizeof az);
			field(line, 7 + k * 4, snr, sizeof snr);
			int n = (int)num(prn, 0);
			if (n > 0 && n < 256) sat_seen(sys_of(line[2], n, 0), n, (int)num(el, 0), (int)num(az, 0), (int)num(snr, 0));
		}
		mark_used();
	}
}

static int month_days(int year, int month)
{
	static const uint8_t d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	return month == 2 && year % 4 == 0 ? 29 : d[(month + 11) % 12];	// (2000 to 2099)
}
static void clock_second(void)
{
	if (++gps.second < 60) return;
	gps.second = 0;
	if (++gps.minute < 60) return;
	gps.minute = 0;
	if (++gps.hour < 24) return;
	gps.hour = 0;
	if (!gps.have_time) return;
	if (++gps.day <= month_days(2000 + gps.year, gps.month)) return;
	gps.day = 1;
	if (++gps.month <= 12) return;
	gps.month = 1; gps.year++;
}
int gps_set_time(int src, int year, int month, int day, int hour, int minute, int second)
{
	if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) return 0;
	if (src == GPS_TIME_RTC && (!year || gps.time_src != GPS_TIME_NONE)) return 0;
	if (src == GPS_TIME_APRS && gps.time_src != GPS_TIME_NONE && gps.time_src != GPS_TIME_APRS) return 0;
	if (src == GPS_TIME_RDS && gps.time_src != GPS_TIME_NONE && gps.time_src != GPS_TIME_APRS && gps.time_src != GPS_TIME_RDS && gps.time_src != GPS_TIME_RTC) return 0;	// EA7JRS: RDS over none, APRS (1.7: or the RTC's)
	if (year) {
		if (year < 2024 || year > 2079 || month < 1 || month > 12 || day < 1 || day > month_days(year, month)) return 0;
		gps.year = (uint8_t)(year - 2000); gps.month = (uint8_t)month; gps.day = (uint8_t)day; gps.have_time = 1;
	}
	gps.hour = (uint8_t)hour; gps.minute = (uint8_t)minute; gps.second = (uint8_t)second;
	gps.tod_ok = 1; gps.time_src = (uint8_t)src; gps.time_age_s = 0; clk_ms = 0; clk_age_ms = 0;
	return 1;
}
void gps_tick(uint32_t ms)
{
	if (gt.have) gt.good_ms = UINT32_MAX - gt.good_ms < ms ? UINT32_MAX : gt.good_ms + ms;
	gt.c_ms = UINT32_MAX - gt.c_ms < ms ? UINT32_MAX : gt.c_ms + ms;
	if (gt.synced) {
		uint32_t t = gt.ref_ms + ms;
		gt.ref_s += t / 1000u; gt.ref_ms = (uint16_t)(t % 1000u);
	}
	if (gt.suspect && gt.cand) {
		uint32_t t = gt.rec_ms + ms;
		gt.rec_ms = (uint16_t)(t > 30000u ? 30000u : t);
	}
	if (gps.tod_ok) {		// the clock, by itself
		clk_ms += ms; while (clk_ms >= 1000) { clk_ms -= 1000; clock_second(); }
		clk_age_ms += ms; while (clk_age_ms >= 1000) { clk_age_ms -= 1000; gps.time_age_s++; }
	}
	if (rmc_ms < 60000) rmc_ms += ms;
	if (fix_ms < 600000) fix_ms += ms;	// (EA7JRS)
	if (quiet_ms < 60000) quiet_ms += ms;
	if ((gps.fix || gt.raw_fix) && rmc_ms > 5000) {
		if (!gt.suspect || gt.disabled) { gps.fix = 0; gps.alt_ok = 0; gps.speed_kmh10 = 0; }	// nothing for 5 s: no longer a fix
		if (gt.raw_fix) gt_loss();
	}
	if (quiet_ms > 10000 && (gps.nsat || gps.used || gps.mode)) {	// the module is silent (or off)
		gps.nsat = gps.in_view = gps.used = gps.mode = gps.quality = 0; gps.hdop10 = gps.pdop10 = 0; nusedl = nupend = 0;
	}
	if ((!gps.fix || (gt.suspect && !gt.disabled)) && gps.had_fix) { age_ms += ms; while (age_ms >= 1000) { age_ms -= 1000; gps.age_s++; } }
}

// ---- EA7JRS (Copyright (C) 2026 Manuel - EA7JRS): what the radio does with the fixes ----
// Flat earth over the short distances used here: 1e-5 degree of latitude is 1.11195 m, of longitude that by cos(lat)
static int32_t cos1000(int32_t la)	// cos(latitude) x 1000, within 0.2 %
{
	int32_t a = la < 0 ? -la : la; if (a > 9000000) a = 9000000;
	int32_t x = a / 1000;	// hundredths of a degree... in units of 0.01 degree
	// Bhaskara I: cos x = (pi^2 - 4x^2) / (pi^2 + x^2), x in radians; with degrees d: (32400 - 4d^2) / (32400 + d^2)
	int64_t d = x;	// d in 0.01 degree
	int64_t n = 324000000LL - 4 * d * d, m = 324000000LL + d * d;
	return (int32_t)(n * 1000 / m);
}
static void dxy(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2, int32_t *dx, int32_t *dy)	// decimetres, east and north
{
	*dy = (int32_t)((int64_t)(la2 - la1) * 111195 / 10000);
	*dx = (int32_t)((int64_t)(lo2 - lo1) * 111195 / 10000 * cos1000((la1 + la2) / 2) / 1000);
}
static uint32_t dist_dm(int32_t dx, int32_t dy) { uint64_t v = (uint64_t)((int64_t)dx * dx + (int64_t)dy * dy), r = 0, b = (uint64_t)1 << 62; while (b > v) b >>= 2; while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; } return (uint32_t)r; }
static const int16_t sin_t[91] = { 0,17,35,52,70,87,105,122,139,156,174,191,208,225,242,259,276,292,309,326,342,358,375,391,407,423,438,454,469,485,500,
	515,530,545,559,574,588,602,616,629,643,656,669,682,695,707,719,731,743,755,766,777,788,799,809,819,829,839,848,857,866,875,883,891,899,906,914,921,927,934,940,
	946,951,956,961,966,970,974,978,982,985,988,990,993,995,996,998,999,999,1000,1000 };
static int sin1000(int deg) { deg %= 360; if (deg < 0) deg += 360; return deg <= 90 ? sin_t[deg] : deg <= 180 ? sin_t[180 - deg] : deg <= 270 ? -sin_t[deg - 180] : -sin_t[360 - deg]; }
static int bearing10(int32_t x, int32_t y)	// the bearing of (east x, north y), degrees x 10, 0..3599
{
	if (!x && !y) return 0;
	int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
	// atan of the smaller over the larger, degrees x 10 (0..450), within 0.1 degree
	// (atan r = 45 r - r (r - 1) (14.02 + 3.79 r) degrees, r = 0..1, in whole numbers: R = r x 1000; no floating point here)
	int64_t R = (int64_t)(ax < ay ? ax : ay) * 1000 / (ax < ay ? ay : ax);
	int a = (int)((450LL * R * 1000000 - R * (R - 1000) * (14020 + 3790 * R / 1000) * 10 + 500000000) / 1000000000);
	int deg = ax < ay ? a : 900 - a;		// from north towards east
	if (y < 0) deg = 1800 - deg;
	if (x < 0) deg = 3600 - deg;
	return (deg % 3600 + 3600) % 3600;
}
static int32_t an_la, an_lo; static uint8_t lp_bad, an_ok, hv_ok;
static int32_t hx, hy;			// the heading's unit vector x 10000, filtered

static void heading_in(int d10, int w)	// a heading measured, weight w of 8
{
	int32_t x = sin1000(d10 / 10) * 10, y = sin1000(d10 / 10 + 90) * 10;
	if (!hv_ok) { hx = x; hy = y; hv_ok = 1; } else { hx += (x - hx) * w / 8; hy += (y - hy) * w / 8; }
	gps.hdg10 = (uint16_t)bearing10(hx, hy);
}
static void fix_kept(void)	// a fix read from RMC: kept or left out, then the heading and the average
{
	int32_t dx, dy;
	if (lp_ok && fix_ms < 60000) {	// (a minute or more without one: anywhere goes, the GPS may have been off)
		dxy(lp_la, lp_lo, gps.lat_e5, gps.lon_e5, &dx, &dy);
		uint32_t d = dist_dm(dx, dy), s = fix_ms < 1000 ? 1 : fix_ms / 1000;	// decimetres, seconds
		uint32_t v = gps.speed_kmh10 > 500 ? gps.speed_kmh10 : 500;		// at least 50 km/h
		uint32_t allow = v * s * 2 * 10 / 36 + 1000;				// twice what the speed allows, + 100 m
		if (d > allow && lp_bad < 3) { lp_bad++; gps.jumps++; gps.lat_e5 = lp_la; gps.lon_e5 = lp_lo; return; }	// left out
	}
	lp_bad = 0; lp_la = gps.lat_e5; lp_lo = gps.lon_e5; lp_ok = 1; fix_ms = 0;
	// the heading: the GPS course from 10 km/h; slower, the direction of the last 15 m or more moved (the course
	// a module gives at walking speed wanders 20 degrees and more); standing still, it stays (hdg_live 0)
	gps.hdg_live = 0;
	if (gps.speed_kmh10 >= 100 && gps.have_course) { heading_in(gps.course10, 5); gps.hdg_conf = 2; gps.hdg_live = 1; an_la = gps.lat_e5; an_lo = gps.lon_e5; an_ok = 1; }
	else if (gps.speed_kmh10) {
		if (!an_ok) { an_la = gps.lat_e5; an_lo = gps.lon_e5; an_ok = 1; }
		dxy(an_la, an_lo, gps.lat_e5, gps.lon_e5, &dx, &dy);
		if (dist_dm(dx, dy) >= 150) { heading_in(bearing10(dx, dy), 4); if (gps.hdg_conf < 1 || gps.speed_kmh10 < 100) gps.hdg_conf = 1; gps.hdg_live = 1; an_la = gps.lat_e5; an_lo = gps.lon_e5; }
		else gps.hdg_live = gps.hdg_conf != 0;
	}
	// standing still: the fixes averaged (up to 10 minutes' worth, the older half let go then); moving, none
	if (gps.speed_kmh10) { gps.avg_n = 0; return; }
	if (gps.avg_n) { dxy(gps.avg_la, gps.avg_lo, gps.lat_e5, gps.lon_e5, &dx, &dy); if (dist_dm(dx, dy) > 500) gps.avg_n = 0; }	// 50 m away: moved
	if (!gps.avg_n) { av_sla = av_slo = 0; }
	if (gps.avg_n >= 600) { av_sla /= 2; av_slo /= 2; gps.avg_n /= 2; }
	av_sla += gps.lat_e5; av_slo += gps.lon_e5; gps.avg_n++;
	gps.avg_la = (int32_t)(av_sla / gps.avg_n); gps.avg_lo = (int32_t)(av_slo / gps.avg_n);
}
int gps_best(int32_t *la, int32_t *lo)
{
	if (gt.suspect && !gt.disabled) { *la = gt.lat; *lo = gt.lon; return 1; }
	if (!gps.fix && !gps.had_fix) return 0;
	if (gps.fix && gps.avg_n >= 10) { *la = gps.avg_la; *lo = gps.avg_lo; } else { *la = gps.lat_e5; *lo = gps.lon_e5; }
	return 1;
}
int gps_error_m(void)	// HDOP x 5 m (a usual user range error), less with the average (by the root of the count, down to a third)
{
	if (!gps.fix || !gps.hdop10) return 0;
	int e = (gps.hdop10 * 5 + 5) / 10;
	if (gps.avg_n >= 10) { int k = gps.avg_n >= 90 ? 3 : gps.avg_n >= 40 ? 2 : 1; e = (e + k - 1) / k; }
	return e < 1 ? 1 : e;
}
int gps_good(void) { return gps.fix && gps.mode != 1 && (!gps.hdop10 || gps.hdop10 <= 50); }
int gps_zone_good(void) { return gps_zone_raw_valid&&gps_good()&&gt.raw_fix&&!gt.off&&!gps_check_suspect()&&rmc_ms<=5000&&fix_ms<=5000&&gps.age_s==0; }

#define RXN 512			// half a second at 9600 baud: longer than a flash sector takes to erase
static char rxq[RXN];
static volatile uint32_t rx_h, rx_t;	// (rx_h moved by gps_sample, also from an interrupt; rx_t by the main loop only)
void gps_rx(char c) { if (rx_h - rx_t < RXN) { rxq[rx_h & (RXN - 1)] = c; WX_SYNC(); rx_h++; } else gps.lost++; }
int gps_rx_get(void) { if (rx_t == rx_h) return -1; int c = (uint8_t)rxq[rx_t & (RXN - 1)]; WX_SYNC(); rx_t++; return c; }

void gps_byte(char c)
{
	if (c == '$') { if (len) gps.bad++; len = 0; }	// (a line whose end was lost)
	if (c == '\r' || c == '\n') {
		if (len > 6 && line[0] == '$') { line[len] = 0; parse(); }
		len = 0;
		return;
	}
	if (len < (int)sizeof line - 1) line[len++] = c;
}
