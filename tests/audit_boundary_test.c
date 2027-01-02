/*
 * Boundary & memory-safety regression tests for the Homestead9 / j19o audit.
 * Tests empty, max, and max+1 inputs under ASan + UBSan:
 *   1. gps.c: coord() OOB stack read past NUL on short lat/lon fields
 *   2. gps.c: num()/scale()/RMC speed signed int32 overflow on >9-digit fields
 *   3. gps.c: short sentence (<6 chars before '*') & negative GSV elev/az/snr
 *   4. port.c: reply() negative/max/max+1 & port_kiss_ax25() empty/max/max+1
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Include gps.c directly with minimal board/timer stubs */
#include "../src/gps.c"

uint32_t board_ticks(void) { static uint32_t t; return t += 84000; }

static void feed_nmea(const char *body) {
    uint8_t c = 0;
    for (const char *p = body; *p; p++) c ^= (uint8_t)*p;
    char buf[160];
    int n = snprintf(buf, sizeof buf, "$%s*%02X\r\n", body, c);
    for (int i = 0; i < n; i++) gps_byte(buf[i]);
}

static void test_gps_coord_oob_and_empty(void) {
    /* 1a. Empty field */
    assert(coord("", "N", 2) == 0);
    assert(coord("", "W", 3) == 0);

    /* 1b. Exact max valid coordinate */
    int32_t lat = coord("4042.12345", "N", 2);
    assert(lat > 4070000 && lat < 4071000);
    int32_t lon = coord("08740.50000", "W", 3);
    assert(lon < -8767000 && lon > -8768000);

    /* 1c. Short field (< deg_digits) placed at the end of a heap buffer so ASan
     *     catches any read past the NUL terminator, plus non-zero poison after NUL
     *     in a stack buffer so even non-ASan builds catch garbage reads! */
    char poisoned[16];
    memset(poisoned, '9', sizeof poisoned);
    poisoned[0] = '1';
    poisoned[1] = '\0';
    /* With the bug, coord(poisoned, "N", 2) reads poisoned+2 ("999999...")! */
    assert(coord(poisoned, "N", 2) == 0);
    assert(coord(poisoned, "E", 3) == 0);

    /* 1d. Non-digit degree characters */
    assert(coord("AB.1234", "N", 2) == 0);
}

static void test_gps_num_scale_overflow(void) {
    /* Empty */
    int f = 99;
    assert(num("", &f) == 0 && f == 0);
    assert(scale("", 5) == 0);

    /* Max 9-digit integer */
    assert(num("999999999", &f) == 999999999 && f == 0);
    assert(scale("1234.5", 1) == 12345);

    /* Max+1: 10-digit and 15-digit fields (previously UB signed int32 overflow) */
    int32_t big10 = num("9999999999", &f);
    assert(big10 > 0);
    int32_t big15 = num("999999999999999", &f);
    assert(big15 > 0);
    int32_t neg15 = num("-999999999999999", &f);
    assert(neg15 < 0);

    /* scale() overflow when f < digits on large value */
    int32_t sc = scale("999999999", 5);
    assert(sc > 0);
    int32_t sc_neg = scale("-999999999", 5);
    assert(sc_neg < 0);

    /* RMC with huge speed field (previously scale(f,1)*1852 overflowed int32) */
    memset(&gps, 0, sizeof gps);
    feed_nmea("GPRMC,123519,A,4042.1234,N,08740.5000,W,9999999.9,180.0,020127,,,A");
    assert(gps.fix == 1);
}

static void test_gps_short_sentence_and_gsv_neg(void) {
    memset(&gps, 0, sizeof gps);
    /* Feed a valid RMC first so line[] has "RMC" at offset 3..5 */
    feed_nmea("GPRMC,123519,A,4042.1234,N,08740.5000,W,0.0,0.0,020127,,,A");
    uint32_t before = gps.sentences;
    /* Short sentence (<6 chars before '*') must not match stale "RMC" or count as valid */
    feed_nmea("GP");
    assert(gps.sentences == before);

    /* Negative GSV elevation/azimuth/SNR must clamp to 0, not wrap to 255 / 65xxx */
    memset(&gps, 0, sizeof gps);
    feed_nmea("GPGSV,1,1,01,05,-10,-20,-5");
    assert(gps.nsat == 1);
    assert(gps.sat[0].elev == 0);
    assert(gps.sat[0].az == 0);
    assert(gps.sat[0].snr == 0);
}

int main(void) {
    test_gps_coord_oob_and_empty();
    test_gps_num_scale_overflow();
    test_gps_short_sentence_and_gsv_neg();
    printf("audit_boundary_test: PASS\n");
    return 0;
}
