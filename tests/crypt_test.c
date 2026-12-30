#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "../src/crypt.h"
#include "dmr/dmrAes.h"
void ambeFecDecode(const uint8_t *f, uint8_t *b, void *x) { (void)f; (void)b; (void)x; }
void dmrPrivacyAmbeEncode(const uint8_t *a, uint8_t *b) {(void)a;(void)b;}
void dmrPrivacyAmbeExtract(const uint8_t *a, uint8_t *b) {(void)a;(void)b;}
uint32_t ambeGolay24Encode(uint16_t d) { return d; }
static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } else printf("ok   %s\n", m); } while (0)
int main(void)
{
	// FIPS-197 C.1 / C.3
	uint8_t k[32], p[16], o[16];
	for (int i = 0; i < 32; i++) k[i] = (uint8_t)i;
	for (int i = 0; i < 16; i++) p[i] = (uint8_t)(i * 0x11);
	static const uint8_t c128[16] = {0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
	static const uint8_t c256[16] = {0x8e,0xa2,0xb7,0xca,0x51,0x67,0x45,0xbf,0xea,0xfc,0x49,0x90,0x4b,0x49,0x60,0x89};
	aes_init(k, 128); aes_block(p, o); CHECK(!memcmp(o, c128, 16), "AES-128 FIPS vector");
	aes_init(k, 256); aes_block(p, o); CHECK(!memcmp(o, c256, 16), "AES-256 FIPS vector");
	// AES-256 superframe keystream vs RadioFoundry's, over 3 superframes and all bursts
	uint8_t key[32]; for (int i = 0; i < 32; i++) key[i] = (uint8_t)(0xA5 ^ i * 7);
	aes256_ctx_t ctx; aes256Init(&ctx, key);
	crypt_set(PRIV_AES256, 0, 9, key, 1);
	uint32_t mi = 0x12345678;
	uint8_t pi[10] = { 0x25, 0x10, 9, 0x12, 0x34, 0x56, 0x78, 0, 0, 1 };
	crypt_rx_call(1); crypt_rx_pi(pi);
	int same = 1;
	for (int sf = 0; sf < 3; sf++) {
		crypt_rx_burst_a(1000 + 360 * sf);
		uint8_t iv[16]; dmrAesIv(mi, sf, iv);
		for (int vi = 0; vi < 6; vi++) {
			uint8_t ks[21]; dmrAesBurstKeystream(&ctx, iv, vi, ks);
			for (int f = 0; f < 3; f++) {
				uint8_t b[49] = { 0 };
				if (!crypt_rx_frame(b, vi + 1, f)) same = 0;
				for (int i = 0; i < 49; i++) if (b[i] != ((ks[7 * f + i / 8] >> (7 - i % 8)) & 1)) same = 0;
			}
		}
	}
	CHECK(same, "AES-256 DMRA keystream = RadioFoundry's (3 superframes)");
	// a missed superframe in a fade: counted by time
	crypt_rx_pi(pi); crypt_rx_burst_a(0); crypt_rx_burst_a(720);	// sf 0, then sf 2
	{ uint8_t iv[16], ks[21], b[49] = {0}; dmrAesIv(mi, 2, iv); dmrAesBurstKeystream(&ctx, iv, 0, ks); crypt_rx_frame(b, 1, 0);
	  int s = 1; for (int i = 0; i < 49; i++) if (b[i] != ((ks[i / 8] >> (7 - i % 8)) & 1)) s = 0; CHECK(s, "a missed superframe keeps the keystream in step"); }
	// wrong key id: muted
	pi[2] = 8; crypt_rx_pi(pi); crypt_rx_burst_a(0); { uint8_t b[49] = {0}; CHECK(crypt_rx_frame(b, 1, 0) == 0 && crypt_rx_state() == 2, "another key ID is muted"); }
	// TX then RX round trip, AES-128, EP and the basics
	int types[] = { PRIV_AES128, PRIV_AES256, PRIV_EP, PRIV_BASIC, PRIV_ANYTONE };
	for (int t = 0; t < 5; t++) {
		crypt_set(types[t], 179, 5, key, 1);
		uint8_t txpi[10]; int hasp = crypt_tx_begin(0xBEEF + t, txpi, 91);
		uint8_t orig[49], b[49]; for (int i = 0; i < 49; i++) orig[i] = (uint8_t)((i * 13 + t) % 3 == 0);
		crypt_rx_call(1); if (hasp) crypt_rx_pi(txpi); else crypt_rx_call(1);
		int ok = 1;
		for (int sf = 0; sf < 4; sf++) {
			if (hasp) crypt_rx_burst_a(360 * sf + 5);
			for (int fi = 0; fi < 18; fi++) {
				memcpy(b, orig, 49); crypt_tx_frame(b, sf, fi);
				int changed = memcmp(b, orig, 49) != 0;
				crypt_rx_frame(b, fi / 3 + 1, fi % 3);
				if (memcmp(b, orig, 49) || !changed) ok = 0;
			}
		}
		char m[64]; snprintf(m, sizeof m, "%s: TX encrypts, RX gets it back", priv_names[types[t]]);
		CHECK(ok, m);
	}
	// Moto Basic key 179: table seed 0xDCB9
	crypt_set(PRIV_BASIC, 179, 0, key, 0);
	{ uint8_t b[49] = {0}; crypt_rx_call(1); crypt_rx_frame(b, 1, 0); uint32_t v = 0; for (int i = 0; i < 16; i++) v = v << 1 | b[16 + i]; CHECK(v == 0xDCB9, "Basic key 179 = 0xDCB9"); }
	// ---- 1.8-homestead19c: AES fade-at-start rescue ----
	// PI header at t=1000 ms; burst k (A=0) of superframe n arrives at 1000 + 60 + 60k + 360n.
	{
		uint8_t key2[32]; for (int i = 0; i < 32; i++) key2[i] = (uint8_t)(0x3C ^ i * 5);
		crypt_set(PRIV_AES256, 0, 9, key2, 1);
		uint8_t txpi[10]; crypt_tx_begin(0x1234, txpi, 91);
		static uint8_t air[6][6][3][49];
		uint8_t orig[49]; for (int i = 0; i < 49; i++) orig[i] = (uint8_t)((i * 7 + 3) % 5 == 0);
		for (int sf = 0; sf < 6; sf++) for (int vi = 0; vi < 6; vi++) for (int f = 0; f < 3; f++) {
			memcpy(air[sf][vi][f], orig, 49); crypt_tx_frame(air[sf][vi][f], sf, vi * 3 + f);
		}
		#define T_PI 1000u
		#define T_BURST(n, k) (T_PI + 60u + 60u * (uint32_t)(k) + 360u * (uint32_t)(n))
		int bad;
		for (int stamped = 0; stamped < 2; stamped++) {
			crypt_rx_new(1); crypt_rx_pi(txpi); if (stamped) crypt_rx_pi_time(T_PI);
			bad = 0;
			for (int sf = 0; sf < 6; sf++) {
				crypt_rx_burst_a(T_BURST(sf, 0));
				for (int vi = 0; vi < 6; vi++) for (int f = 0; f < 3; f++) {
					uint8_t b[49]; memcpy(b, air[sf][vi][f], 49); crypt_rx_frame(b, vi + 1, f);
					if (memcmp(b, orig, 49)) bad++;
				}
			}
			CHECK(!bad, stamped ? "fade rescue: normal call with the PI stamped, all recovered" : "fade rescue: normal call without a PI stamp (as before), all recovered");
		}
		for (int lost = 1; lost <= 2; lost++) {
			crypt_rx_new(1); crypt_rx_pi(txpi); crypt_rx_pi_time(T_PI);
			bad = 0;
			for (int sf = lost; sf < 6; sf++) {
				crypt_rx_burst_a(T_BURST(sf, 0));
				for (int vi = 0; vi < 6; vi++) for (int f = 0; f < 3; f++) {
					uint8_t b[49]; memcpy(b, air[sf][vi][f], 49); crypt_rx_frame(b, vi + 1, f);
					if (memcmp(b, orig, 49)) bad++;
				}
			}
			CHECK(!bad, lost == 1 ? "fade rescue: first burst A lost, superframes 1.. recovered" : "fade rescue: first two burst As lost, superframes 2.. recovered");
		}
		crypt_rx_new(1); crypt_rx_pi(txpi);
		crypt_rx_burst_a(T_BURST(1, 0));
		{ uint8_t b[49]; memcpy(b, air[1][0][0], 49); crypt_rx_frame(b, 1, 0); CHECK(memcmp(b, orig, 49) != 0, "without the PI stamp a lost first burst A still misaligns (the old behaviour)"); }
		crypt_rx_new(1); crypt_rx_pi(txpi); crypt_rx_pi_time(T_PI);
		bad = 0;
		for (int vi = 1; vi < 6; vi++) {
			crypt_rx_burst_v(vi + 1, T_BURST(0, vi));
			for (int f = 0; f < 3; f++) { uint8_t b[49]; memcpy(b, air[0][vi][f], 49); if (!crypt_rx_frame(b, vi + 1, f) || memcmp(b, orig, 49)) bad++; }
		}
		CHECK(!bad, "fade rescue: burst A of superframe 0 lost, its B-F still decrypted");
		bad = 0;
		for (int sf = 1; sf < 4; sf++) {
			crypt_rx_burst_a(T_BURST(sf, 0));
			for (int vi = 0; vi < 6; vi++) for (int f = 0; f < 3; f++) {
				uint8_t b[49]; memcpy(b, air[sf][vi][f], 49); crypt_rx_frame(b, vi + 1, f);
				if (memcmp(b, orig, 49)) bad++;
			}
		}
		CHECK(!bad, "fade rescue: then superframes 1.. stay in step");
		for (int j = -25; j <= 25; j += 50) {
			crypt_rx_new(1); crypt_rx_pi(txpi); crypt_rx_pi_time(T_PI);
			crypt_rx_burst_a(T_BURST(2, 0) + (uint32_t)j);
			uint8_t b[49]; memcpy(b, air[2][0][0], 49); crypt_rx_frame(b, 1, 0);
			CHECK(!memcmp(b, orig, 49), j < 0 ? "fade rescue: 25 ms early still placed in superframe 2" : "fade rescue: 25 ms late still placed in superframe 2");
		}
		crypt_rx_new(1); crypt_rx_call(1);
		crypt_rx_burst_v(3, 5000); crypt_rx_burst_a(5060);
		{ uint8_t b[49] = { 0 }; CHECK(crypt_rx_frame(b, 1, 0) == 0 && crypt_rx_state() == 2, "late entry without a PI header: still muted, unchanged"); }
		crypt_rx_new(1); crypt_rx_pi(txpi); crypt_rx_pi_time(T_PI);
		crypt_rx_burst_a(T_PI + 300000u);
		{ uint8_t b[49]; memcpy(b, air[0][0][0], 49); crypt_rx_frame(b, 1, 0); CHECK(!memcmp(b, orig, 49), "implausible PI-to-voice gap: taken as superframe 0"); }
	}
	printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails != 0;
}
