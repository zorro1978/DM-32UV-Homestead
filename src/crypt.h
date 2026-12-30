// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32: DMR voice privacy with your own keys. The keystream goes onto each AMBE+2 frame's 49 parameter bits.
//   Moto Basic (key 1-255), Anytone/Baofeng 16-bit Basic, Moto Enhanced (ARC4, 40-bit key), AES-128 and AES-256
//   (the DMRA scheme: a PI header with algorithm, key ID and a 32-bit MI; OFB, first block skipped, 7 bytes a frame)
#pragma once
#include <stdint.h>
enum { PRIV_OFF, PRIV_BASIC, PRIV_ANYTONE, PRIV_EP, PRIV_AES128, PRIV_AES256, PRIV_N };
extern const char *const priv_names[PRIV_N];
void crypt_set(int type, uint16_t basic_key, uint8_t key_id, const uint8_t key[32], int tx);
int crypt_type(void);
int crypt_tx_default(void);	int crypt_tx_on(void);				// our transmissions are encrypted
void crypt_set_chan_lock(int lock);		// 1.8-homestead9: 0 unlocked, 1 force AES, 2 force clear
int crypt_chan_lock(void);
// receive
void crypt_rx_call(int lc_private);		// a voice LC (header or late entry): a new call
void crypt_rx_new(int lc_private);		// 1.1.2: a voice LC header: a new call, clear until its PI header
void crypt_rx_pi(const volatile uint8_t *pi);	// a PI header
void crypt_rx_burst_a(uint32_t ms);	// burst A heard at this time (the superframe count)
void crypt_rx_pi_time(uint32_t ms);		// 1.8-homestead19d: the PI header arrived at this time (fade-at-start rescue)
void crypt_rx_burst_v(int burst, uint32_t ms);	// 1.8-homestead19d: voice burst B-F heard before any burst A		// burst A heard at this time (the superframe count)
int crypt_rx_frame(uint8_t bits[49], int burst, int f);	// 1 played (decrypted or clear), 0 can't: play silence
int crypt_rx_state(void);			// 0 clear, 1 decrypting, 2 encrypted without our key
uint32_t crypt_rx_mi(void);			// 1.8-homestead14: received 32-bit MI (0 if none)
// transmit
uint8_t crypt_tx_begin(uint32_t seed, uint8_t pi[10], uint32_t dst);	// 1 if a PI header goes out (pi filled)
void crypt_tx_frame(uint8_t bits[49], int sf, int fi);	// fi 0..17 in superframe sf
void crypt_tx_late(uint8_t *frame27, int sf, int vi);	// the next MI in burst vi's LSBs (AES / EP)
void crypt_boot(void);				// 1.8-homestead9: count this boot (once)
// for tests
void aes_init(const uint8_t *key, int bits);
void aes_block(const uint8_t in[16], uint8_t out[16]);
// 1.8-homestead13: AES-256/128 CTR+MAC for Farm UDP 4002 packets (WXD distress, WXP waypoint)
int crypt_farm_seal(uint32_t src, uint32_t nonce, uint8_t flags, uint8_t *payload, int len, uint8_t mac2[2]);
int crypt_farm_open(uint32_t src, uint32_t nonce, uint8_t flags, uint8_t *payload, int len, const uint8_t mac2[2]);
// 1.8-homestead17: AES-keyed GPS-time channel rotation slot -> 0..3 (never exposes key)
uint8_t crypt_farm_rot_slot(uint64_t slot_num);
// 1.8-homestead18: Grace-window RX (prev key), OTA staged RX (next key), KCV/fingerprint, 256-bit keygen
uint8_t crypt_key_id(void);
void crypt_set_prev(uint8_t prev_kid, const uint8_t prev_key[32], int active);
void crypt_set_next(uint8_t next_kid, const uint8_t next_key[32], int active);
int crypt_rx_matched_slot(void);		// 0=active, 1=prev (grace), 2=next (staged auto-adopt)
int crypt_farm_open_ex(uint32_t src, uint32_t nonce, uint8_t flags, uint8_t *payload, int len, const uint8_t mac2[2], int *used_slot_out);
void crypt_key_kcv(const uint8_t key32[32], uint8_t kcv6[6]);
void crypt_active_fp(char out13[13]);		// 12 lowercase hex chars + NUL (never exposes key)
void crypt_gen_key256(uint32_t extra_mix, uint8_t out32[32]);
// 1.8-homestead19: Stun/Wipe 4-byte AES-keyed MAC, one-way 8-byte PIN hash, RAM key zeroize
int crypt_sec_mac4(uint32_t src, uint32_t dst, uint8_t action, uint32_t ctr, uint8_t out4[4]);
void crypt_pin_hash8(const char pin4[4], uint8_t out8[8]);
void crypt_zeroize_ram(void);
