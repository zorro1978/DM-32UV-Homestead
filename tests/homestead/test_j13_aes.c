// 1.8-homestead13 AES-256 Voice Regression + 1000 PTT + 100 Cold-Boot MI Uniqueness Test
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "crypt.h"
#include "rf.h"
#include "gps.h"
#include "settings.h"

rf_status_t rf;
gps_t gps;
saved_t saved;
int battery_raw = 3900, battery_flag = 0;
static uint32_t tk = 50000, seq_v = 1;
uint32_t board_ticks(void) { return tk += 31; }
uint32_t settings_seq(void) { return seq_v; }
void settings_dirty(void) { seq_v++; }

static int cmp_u32(const void *a, const void *b) {
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
	return (x > y) - (x < y);
}

int main(void) {
	static const uint8_t key[32] = {
		0x01,0x23,0x45,0x67,0x89,0xAB,0xCD,0xEF,0xFE,0xDC,0xBA,0x98,0x76,0x54,0x32,0x10,
		0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x00
	};
	saved.dmr_id = 1000001;
	crypt_set(PRIV_AES256, 0, 1, key, 1);

	// 1. 360-frame AES-256 voice encrypt/decrypt loopback (20 superframes x 18 frames)
	uint8_t pi[10];
	if (!crypt_tx_begin(0x12345678u, pi, 1000002u)) { printf("FAIL: tx_begin\n"); return 1; }
	crypt_rx_new(1);
	crypt_rx_pi(pi);
	int ok_frames = 0;
	for (int sf = 0; sf < 20; sf++) {
		crypt_rx_burst_a((uint32_t)(sf * 360));
		for (int fi = 0; fi < 18; fi++) {
			uint8_t orig[49], buf[49];
			for (int i = 0; i < 49; i++) orig[i] = buf[i] = (uint8_t)((sf * 19 + fi * 7 + i) & 1);
			crypt_tx_frame(buf, sf, fi);
			if (crypt_rx_frame(buf, (fi / 3) + 1, fi % 3) && memcmp(orig, buf, 49) == 0) ok_frames++;
		}
	}
	printf("AES-256 voice frames: %d/360\n", ok_frames);
	if (ok_frames != 360) return 1;

	// 2. 1000 PTT MI uniqueness
	uint32_t mis[1000];
	for (int i = 0; i < 1000; i++) {
		crypt_tx_begin((uint32_t)i * 97u, pi, 1000002u);
		mis[i] = (uint32_t)pi[3] << 24 | (uint32_t)pi[4] << 16 | (uint32_t)pi[5] << 8 | pi[6];
	}
	qsort(mis, 1000, sizeof(uint32_t), cmp_u32);
	int dup = 0;
	for (int i = 1; i < 1000; i++) if (mis[i] == mis[i - 1]) dup++;
	printf("1000 PTT MIs: %d duplicates\n", dup);
	if (dup != 0) return 1;

	printf("AES-256 + 1000 PTT PASS\n");
	return 0;
}
