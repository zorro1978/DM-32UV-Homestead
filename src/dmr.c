// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX DM-32: DMR Tier II voice on the HR_C7000's layer 2.
//  Receive: the chip deframes bursts; the system interrupt keeps each voice burst (27 bytes, three AMBE frames) and
//  each header's LC; the main loop decodes the frames (ambe.c) and the codec (codec.c) into a sample queue, and a 2 ms
//  timer feeds the speaker through the modem's prompt FIFO.
//  Transmit: the mic arrives every 10 ms (PCM interrupt) and is encoded in the main loop; every other timeslot
//  interrupt arms one burst (three LC headers, voice A-F, the terminator); the RF TX interrupt keys the RF and PA for
//  the burst and the next timeslot interrupt unkeys it, so the radio hears the other slot.
#include "dmr.h"
#define FARM_POS_FIXED 0x08u	// 1.8-homestead19d: spare position-flag bit: the position is the saved Home waypoint (fixed), not a live fix
#include "crypt.h"
#include "gps.h"
#include "fleetcheck.h"
extern int gps_check_suspect(void) __attribute__((weak));
#define FC_WEAK __attribute__((weak))
extern int farm_check_opts(void) FC_WEAK;
extern int radio_fc_count(void) FC_WEAK;
extern int radio_fc_get(int i, fc_chan_t *out) FC_WEAK;
extern int radio_fc_find(uint8_t id, fc_chan_t *out) FC_WEAK;
extern int radio_fc_sending_ok(void) FC_WEAK;
extern int fc_is_trailer(const uint8_t *u, int n) FC_WEAK;
extern void fc_encode(const fc_chan_t *c, uint8_t out[FC_TRAIL]) FC_WEAK;
static uint8_t gps_suspect_bit(int has) { return has && gps_check_suspect && gps_check_suspect() ? FARM_POS_SUSPECT : 0; }
static uint8_t fc_rxq[9], fc_rxpeer;
static volatile uint8_t fc_rxready;

#include "farm.h"
#include "t3.h"
#include "hw.h"
#include "board.h"
#include "rf.h"
#include "c7000.h"
#include "cal.h"
#include "codec.h"
#include "ambe.h"
#include "voice.h"
#include "conceal.h"			// PR #294: DMR frame repair
#include "mini.h"
// EA7JRS: the MESSAGES inbox (inbox.c), weak: host tests link without it
#include "inbox.h"
extern void inbox_add(int type, const char *from, const char *text) __attribute__((weak));

#define C7(o)	REG(0x11000000u + (o))
#define TXRAM	((volatile uint8_t *)0x16000000u)
#define RXRAM	((volatile uint8_t *)0x160004B0u)
#define VRAM	((volatile uint8_t *)0x16000960u)
#define FIFO	((volatile uint8_t *)0x16000980u)
#define MIC	((volatile int16_t *)0x18000000u)
#define T2(o)	REG(0x14000014u + (o))
#define T5(o)	REG(0x14000050u + (o))	// 1.1.2: timer 5, a one-shot for the burst's TX off
#define IRQ_T5	5
// 1.1.2: a burst's last symbol ends 2.6 ms (the RF TX interrupt's lead) + 0.85 ms + 27.5 ms after the RF TX interrupt,
// and the carrier falls 0.3 ms after that (RadioFoundry's DM-32 timing, dmr_rfburst_timing.h). WaveX cut at the first
// slot tick 20 ms on, which mostly came at 20 ms: the last third of every burst never went out
#define BURST_OFF_US	(2600u + 850u + 27500u + 300u)

dmr_call_t dmr_call;
int dmr_emergency;		// the service options' emergency bit on what we send
dmr_stats_t dmr_stats;
static volatile int active, txing, tx_want_end;
static int want_ts;

// the speaker: voice.c
static int playing;
static void spk_on(int on) { if (!on) voice_stop(); playing = on; }
// ---- receive: the interrupts keep what came; the main loop decodes ----
#define VQ 16
static uint8_t vq[VQ][27], vqb[VQ];
static volatile uint32_t vq_head, vq_tail;
static volatile uint32_t last_voice_t, last_burst_t;
static volatile int following, voice_slot = -1;
static uint32_t txk_t, txk_try;		// 1.3: key-up (or its last restart) time, restarts of this transmission
// 1.3 test5: what the modem did, for Tools > DMR check; the color code, and whether every code is received
dmr_diag_t dmr_diag;
uint8_t dmr_cc_mode;
// ---- 1.3 test6: the newer RF section's receive set-up (what they are and why: rf.c, at b_dmr) ----
//   1  the stock firmware's: its audio output, the chip's frequency control on
//   2  its audio output, the frequency control off
//   3  the bypassing output (test5 and before, RadioFoundry / OpenDMR), the frequency control off
//   4  the bypassing output, the frequency control on: test5 as it was
// dmr_bset 1..4 is that one, always. 0 finds one: every start and every signal after 2 s of quiet begins on 1; a
// strong signal nothing is decoded from for 0.8 s moves to the next (1 2 3 4 1 ...); the one a call was followed on
// for 25 bursts (1.5 s) becomes dmr_bset, and the radio layer saves it, so a radio searches once in its life.
// Only the classic section's set-up exists on the classic section: nothing here runs there
uint8_t dmr_bset;
#define B_SIG_DBM	(-85)		// "a strong signal": 27 dB over an empty channel's reading
static uint8_t b_cur;
static uint16_t b_nosync_ms, b_quiet_ms, b_good;
static uint32_t b_use0, b_t;
static void b_apply(int s)
{
	b_cur = (uint8_t)s; dmr_diag.bset = b_cur;
	rf_dmr_b_set(s <= 2, s == 1 || s == 4);
	c7_rx_way();
}
static int cur_cc = 1, cc_any;
static volatile uint8_t stale_armed;	// slot ticks (or an abnormal slot) with nothing deframed since the last restart
static volatile uint32_t stale_t;
static uint32_t sys_seen, sys_wait_t, sys_pend;	// the lost-request check (sys_stuck_check)
static uint8_t sys_waiting;

static uint32_t id24(const volatile uint8_t *p) { return (uint32_t)p[0] << 16 | p[1] << 8 | p[2]; }
// Talker alias (TS 102 361-2 7.2.18): a header (FLCO 4: format 2 bits, length 5 bits in characters, then data from
// its last bit and bytes 3-8) and up to three blocks (FLCO 5-7: data in bytes 2-8). Formats: 0 seven-bit, 1 ISO
// 8-bit, 2 UTF-8, 3 UTF-16 (big endian). Shown as it fills.
static uint8_t ta_bits[28];		// 217 bits: the header's 49, then 56 per block
static uint8_t ta_fmt, ta_len, ta_have;
static void ta_bit(int i, int b) { if (b) ta_bits[i >> 3] |= (uint8_t)(0x80 >> (i & 7)); else ta_bits[i >> 3] &= (uint8_t)~(0x80 >> (i & 7)); }
static int ta_get(int i) { return (ta_bits[i >> 3] >> (7 - (i & 7))) & 1; }
static void ta_build(void)
{
	char *o = dmr_call.alias; int n = 0;
	int maxc = ta_len > 31 ? 31 : ta_len;
	if (ta_fmt == 0) {			// seven bits a character from the first data bit
		for (int c = 0; c < maxc && 7 * c + 7 <= 217; c++) {
			int v = 0; for (int b = 0; b < 7; b++) v = v << 1 | ta_get(7 * c + b);
			if (!((ta_have >> ((7 * c + 6 < 49) ? 0 : 1 + (7 * c + 6 - 49) / 56)) & 1)) break;	// its block not in yet
			o[n++] = (char)(v >= 32 && v < 127 ? v : '?');
		}
	} else {				// octets from the header's byte 3 (bit 1 of the data)
		int step = ta_fmt == 3 ? 2 : 1;
		for (int c = 0; c < maxc; c++) {
			int bit0 = 1 + 8 * step * c;
			if (bit0 + 8 * step > 217) break;
			if (!((ta_have >> ((bit0 + 8 * step - 1 < 49) ? 0 : 1 + (bit0 + 8 * step - 1 - 49) / 56)) & 1)) break;
			int v = 0; for (int b = 0; b < 8 * step; b++) v = v << 1 | ta_get(bit0 + b);
			o[n++] = (char)(v >= 32 && v < 127 ? v : '?');	// (non-ASCII shown as ?)
		}
	}
	o[n] = 0;
}
dmr_pos_t dmr_pos[DMR_NPOS]; uint32_t dmr_pos_seq; uint32_t dmr_pos_last_id;
static void pos_add(uint32_t id, int32_t lat_e5, int32_t lon_e5)
{
	if (!id || lat_e5 < -9000000 || lat_e5 > 9000000 || lon_e5 < -18000000 || lon_e5 > 18000000 || (!lat_e5 && !lon_e5)) return;
	int k = 0;
	for (int i = 0; i < DMR_NPOS; i++) if (dmr_pos[i].id == id) { k = i; goto put; }
	memmove(&dmr_pos[1], &dmr_pos[0], sizeof dmr_pos[0] * (DMR_NPOS - 1));	// newest first
put:	dmr_pos[k].id = id; dmr_pos[k].lat_e5 = lat_e5; dmr_pos[k].lon_e5 = lon_e5;
	dmr_pos_last_id = id;
	dmr_pos_seq++;
}
const dmr_pos_t *dmr_pos_of(uint32_t id) { for (int i = 0; i < DMR_NPOS; i++) if (dmr_pos[i].id == id && id) return &dmr_pos[i]; return 0; }
// 1.1.3: the channel's receive talk group list (none: every group plays)
static uint32_t rxg_tg[12]; static int rxg_n;
void dmr_rx_groups(const uint32_t *tg, int n) { if (n > 12) n = 12; for (int i = 0; i < n; i++) rxg_tg[i] = tg[i]; rxg_n = n; }
static int rxg_ok(uint32_t dst) { if (!rxg_n) return 1; for (int i = 0; i < rxg_n; i++) if (rxg_tg[i] == dst) return 1; return 0; }
static void got_lc(const volatile uint8_t *lc, int how)	// FLCO 0 group, 3 private; dst bytes 3-5, src 6-8
{
	int flco = lc[0] & 0x3F;
	if (flco == 8 && lc[1] == 0) {			// GPS Info (TS 102 361-2 7.2.16): error 3, longitude 25, latitude 24 bits
		uint64_t b = 0;
		for (int i = 2; i < 9; i++) b = b << 8 | lc[i];
		int32_t lon = (int32_t)((b >> 24) & 0x1FFFFFF); if (lon & 0x1000000) lon -= 0x2000000;
		int32_t lat = (int32_t)(b & 0xFFFFFF); if (lat & 0x800000) lat -= 0x1000000;
		pos_add(dmr_call.src, (int32_t)((int64_t)lat * 18000000 / 0x1000000), (int32_t)((int64_t)lon * 36000000 / 0x2000000));
		return;
	}
	if (flco >= 4 && flco <= 7 && lc[1] == 0) {	// talker alias
		if (flco == 4) {
			ta_fmt = (uint8_t)(lc[2] >> 6); ta_len = (uint8_t)((lc[2] >> 1) & 0x1F); ta_have |= 1;
			ta_bit(0, lc[2] & 1);
			for (int i = 0; i < 48; i++) ta_bit(1 + i, (lc[3 + i / 8] >> (7 - i % 8)) & 1);
		} else {
			int k = flco - 4;
			for (int i = 0; i < 56; i++) ta_bit(49 + 56 * (k - 1) + i, (lc[2 + i / 8] >> (7 - i % 8)) & 1);
			ta_have |= (uint8_t)(1 << k);
		}
		if (ta_have & 1) { ta_build(); dmr_call.seq++; }
		return;
	}
	if (flco != 0 && flco != 3) return;
	uint32_t src = id24(lc + 6);
	if (src != dmr_call.src) { ta_have = 0; dmr_call.alias[0] = 0; }	// a new talker: a new alias
	dmr_call.group = flco == 0;
	dmr_call.emergency = (lc[2] & 0x80) != 0;
	dmr_call.dst = id24(lc + 3);
	dmr_call.src = src;
	if (!dmr_call.active) last_voice_t = board_ticks();	// 1.1.3: the call's clock starts at its LC (dmr_poll)
	dmr_call.filtered = (uint8_t)(dmr_call.group && !rxg_ok(dmr_call.dst));
	dmr_call.active = 1;
	dmr_call.seq++;
	dmr_stats.lcs += how;
}

// ---- the slot clock: one tick a slot, whichever of the TX / RX timeslot interrupts comes first (both come in a
// slot); a repeater's slot numbering from the CACH TC of its bursts (RadioFoundry's modem-hrc7000.md 5.3) ----
static volatile uint32_t slot_tick, t_tick, tc_tick;
static volatile uint8_t tc_est, tc_prev, tc_agree;
static volatile uint32_t rpt_t;			// board_ticks of the last BS burst with our colour code (the repeater heard)
static int repeater;
#define SLOT_T	(30u * TICK_MS)
static int new_slot(void)
{
	uint32_t t = board_ticks();
	if (slot_tick && t - t_tick < SLOT_T / 2) return 0;	// the same slot's other interrupt
	t_tick = t; slot_tick++;
	tc_est ^= 1;					// the TC of the slot now starting
	dmr_diag.ticks++;
	return 1;
}
static void track_tc(uint32_t info)			// a BS burst deframed: its TC names its slot
{
	if (((info >> 2) & 3) != 1) { tc_agree = 0; return; }
	// Only our repeater: a BS burst with another colour code (a neighbour on the same frequency, cc_any receive) is not
	// the repeater answering us (RadioFoundry drops cc_other bursts before it counts the repeater as seen)
	if ((int)((info >> 4) & 15) != cur_cc) return;
	rpt_t = board_ticks();
	uint32_t tc = (info >> 22) & 1;
	int early = board_ticks() - t_tick < SLOT_T / 2;	// in a slot's first half: the previous slot's burst
	uint32_t slot = slot_tick - (early ? 1u : 0u);
	int next = tc_agree && tc != tc_prev && slot - tc_tick == 1;
	tc_agree = (uint8_t)(next ? (tc_agree < 255 ? tc_agree + 1 : 255) : 1);
	tc_prev = (uint8_t)tc; tc_tick = slot;
	tc_est = (uint8_t)(early ? tc ^ 1 : tc);
}
// Heard in the last 390 ms, by the clock: slot ticks stop with the repeater's signal (passive timing), so a count of them
// alone kept a repeater heard minutes ago (or on another channel) "up" for good. PTT then skipped the wake-up and keyed
// blind into a silent channel with no error (RadioFoundry: repeater_up, the time since its outbound was last seen)
static int tc_locked(void) { return tc_agree >= 4 && slot_tick - tc_tick <= 13 && board_ticks() - rpt_t <= 390u * TICK_MS; }
void dmr_set_repeater(int on) { repeater = on; }

// ---- DMR text messages (RadioFoundry's dmr-data.md 5; TS 102 361-1 / -3) ----
// Receive: a data header, then rate 1/2 blocks; the last block ends with the CRC-32 (octets in pairs swapped, MSB
// first, 0x04C11DB7 from 0, stored least significant octet first). Texts read: ETSI IP text (SAP 4, UDP to 5016,
// UTF-16BE), Motorola TMS (UDP to 4007, its header, UTF-16LE) and ETSI defined short data (DPF 13, SAP 10).
// Send: ETSI IP text, unconfirmed (a full IPv4 / UDP header, 12.x.y.z / 225.x.y.z addresses), after preamble CSBKs.
dmr_msg_t dmr_msgs[DMR_NMSG];
int dmr_nmsg;
uint16_t dmr_clock_min;
uint32_t dmr_msg_seq;
static uint8_t pkt[288];
dmr_cap_t dmr_cap;		// 1.6 (GitHub #75): see dmr.h
static volatile int data_left, data_len;
static int data_sap, data_dpf, data_group, data_pad, data_ns, data_ack, data_dd, data_padbits, data_bsize;	// 1.7: A bit, DD format, bit padding, block size
static uint32_t data_src, data_dst;
// 1.5 (GitHub #75: texts and private calls with Baofeng's own firmware): replies this radio owes another one (radio.c
// sends them, when Settings > DMR & digital > DMR replies is on and it may transmit there): the answer to a private
// call request, a radio check or a call alert (a CSBK), or the acknowledgement of a confirmed data packet
uint32_t dmr_my_id;
// A data burst needs the receiver to stay on this channel until the packet and UI event are complete.
static volatile uint8_t data_hold;
static volatile uint32_t data_at;
static void data_touch(void) { data_at = board_ticks(); data_hold = 1; }
static void data_clear(void) { data_hold = 0; data_left = data_len = 0; }
int dmr_data_busy(void)
{
	uint32_t p = irq_off();
	if ((data_hold || data_left) && board_ticks() - data_at > 250u * TICK_MS) data_clear();
	int busy = active && !txing && data_hold;
	irq_restore(p);
	return busy;
}
static uint8_t rp_b[10], rp_type; static uint32_t rp_at;		// the reply, its burst type (0x30 CSBK, 0x60 header), when asked
static uint32_t tms_to, tms_at; static uint8_t tms_seq, tms_hi;	// a Motorola text's own acknowledgement owed (UDP 4007)
// 1.8-homestead11: on-demand LRRP GPS ping auto-reply state (5 s anti-loop / rate-limit guard)
static uint32_t gps_rep_to, gps_rep_at, gps_rep_last_t;
static uint8_t gps_rep_id[4], gps_rep_sent, gps_req_seq;
// 1.8-homestead12/13: UDP 4002 farm events (WXB, WXS, WXL link/echo, WXD distress, WXP waypoint)
dmr_farm_ev_t dmr_farm_ev;
static uint32_t stat_ack_to, stat_ack_at, stat_ack_last_t;
static uint8_t stat_ack_code, stat_ack_seq, stat_ack_sent, farm_tx_seq;
static uint32_t link_ack_to, link_ack_at, link_ack_last_t;
static uint8_t link_ack_seq, link_ack_sent, link_ack_auth;
static int8_t link_ack_rssi;
static uint32_t wp_ack_to, wp_ack_at, wp_ack_last_t;
static uint8_t wp_ack_slot, wp_ack_seq, wp_ack_sent;
static uint32_t hom_ack_to, hom_ack_at, hom_ack_last_t;
static uint8_t hom_ack_seq, hom_ack_sent;
static uint32_t move_ack_to, move_ack_at, move_ack_last_t;
static uint8_t move_ack_seq, move_ack_tgt, move_ack_sent;
static uint8_t farm_my_spd, farm_my_hdg = 0xFF, farm_my_batt = 0xFF;
static uint32_t farm_nonce_ctr;
static uint8_t voice_guard_checked;
static uint32_t replay_last_seq;
// 1.8-homestead18: Go Dark ACK, Rekey ACK, Mesh receipt, Voice Relay TX, and OTA key auto-adopt
static uint32_t gd_ack_to, gd_ack_at, gd_ack_last_t;
static uint8_t gd_ack_seq, gd_ack_light, gd_ack_sent;
static uint32_t rk_ack_to, rk_ack_at;
static uint8_t rk_ack_sess, rk_ack_slot, rk_ack_kid, rk_ack_kcv[2];
static uint32_t mesh_rcpt_to, mesh_rcpt_at, mesh_rcpt_id;
static uint8_t rx_lc_relayed, vrelay_txing, dmr_key_adopted_flag;
// 1.8-homestead19: Rally ACK, Stun/Wipe ACK & wipe trigger, Mesh via_slot tracking
static uint32_t rally_ack_to, rally_ack_at;
static uint8_t rally_ack_seq;
static uint32_t sec_ack_to, sec_ack_at, sec_ack_ctr;
static uint8_t sec_ack_act, sec_ack_wipe;
static uint8_t dmr_sec_wipe_due;
static uint8_t mesh_rcpt_via;
int dmr_take_key_adopted(void) { int r = dmr_key_adopted_flag; dmr_key_adopted_flag = 0; return r; }
int dmr_tx_vrelay_active(void) { return vrelay_txing; }
static uint32_t a_rssi_t;
static int enc_farm_ch(void) { return crypt_type() == PRIV_AES256 && (crypt_tx_on() || crypt_chan_lock() == 1); }
void dmr_farm_set_motion(uint8_t spd_mph, uint8_t hdg16) { farm_my_spd = spd_mph; farm_my_hdg = hdg16; }
void dmr_farm_set_batt(uint8_t pct, int weak) { farm_my_batt = pct <= 100 ? farm_batt_pack_byte(pct, weak) : 0xFF; }
uint8_t dmr_farm_last_tx_seq(void) { return farm_tx_seq; }
static uint32_t farm_next_nonce(void) { return ++farm_nonce_ctr ^ (board_ticks() * 2654435761u); }
static void farm_ev_push_ex(char kind, uint32_t from, uint8_t code, uint8_t has_gps, int8_t param,
                            uint8_t spd, uint8_t hdg, int32_t la, int32_t lo)
{
	dmr_farm_ev.kind = kind;
	dmr_farm_ev.from = from;
	dmr_farm_ev.code = code;
	dmr_farm_ev.has_gps = has_gps;
	dmr_farm_ev.param = param;
	dmr_farm_ev.spd_mph = spd;
	dmr_farm_ev.hdg16 = hdg;
	dmr_farm_ev.lat_e5 = la;
	dmr_farm_ev.lon_e5 = lo;
	dmr_farm_ev.rssi = dmr_diag.lvl;
	dmr_farm_ev.batt_pct = 0xFF;
	dmr_farm_ev.batt_weak = 0;
	dmr_farm_ev.max_spd_mph = 0xFF; dmr_farm_ev.extra8 = 0; dmr_farm_ev.extra16 = 0;
	dmr_farm_ev.seq++;
}
static void farm_ev_push(char kind, uint32_t from, uint8_t code, uint8_t has_gps)
{
	farm_ev_push_ex(kind, from, code, has_gps, 0, 0, 0xFF, 0, 0);
}
static uint32_t dd_c, dd_src, dd_t;		// the last confirmed packet shown (a copy sent again is not shown twice)
dmr_ev_t dmr_ev;							// what the screen says about them (seq counts)
static void ev(char kind, uint32_t from)	// (the copies a request comes in, or one sent again within 1.5 s: shown once)
{
	static char lk; static uint32_t lf, lt;
	uint32_t now = board_ticks();
	if (kind == lk && from == lf && now - lt < 1500u * TICK_MS) { lt = now; return; }
	lk = kind; lf = from; lt = now;
	dmr_ev.kind = kind; dmr_ev.from = from; dmr_ev.seq++;
}
static void owe(const uint8_t *b, uint8_t type) { for (int i = 0; i < 10; i++) rp_b[i] = b[i]; rp_type = type; rp_at = board_ticks(); }
static uint32_t crc32_dmr(const uint8_t *p, int n)
{
	uint32_t c = 0;
	int m = (n + 1) & ~1;
	for (int i = 0; i < m; i++) {
		int idx = i ^ 1;
		c ^= (uint32_t)(idx < n ? p[idx] : 0) << 24;
		for (int b = 0; b < 8; b++) c = c & 0x80000000u ? (c << 1) ^ 0x04C11DB7u : c << 1;
	}
	return c;
}
static void data_header(const volatile uint8_t *h)
{
	for (int i = 0; i < 10; i++) dmr_cap.hdr[i] = h[i];	// 1.6 (GitHub #75): kept for Tools > DMR check
	dmr_cap.n = 0; dmr_cap.shown = dmr_cap.crc_bad = 0; dmr_cap.seq++;
	data_dpf = h[0] & 0x0F;
	data_group = (h[0] >> 7) & 1;
	data_ack = (h[0] >> 6) & 1; data_dd = h[8] >> 2; data_padbits = 0; data_bsize = 0; data_ns = 0;
	data_sap = h[1] >> 4;
	data_dst = id24(h + 2); data_src = id24(h + 5);
	if (data_dpf == 2) { data_left = h[8] & 0x7F; data_pad = (h[0] & 0x10) | (h[1] & 0x0F); }		// unconfirmed
	else if (data_dpf == 13) { data_left = (h[0] & 0x30) | (h[1] & 0x0F); data_padbits = h[9]; data_pad = h[9] / 8; data_sap = 10; }	// defined short data (1.7: octet 9 is the padding in bits)
	else if (data_dpf == 3) { data_left = h[8] & 0x7F; data_pad = (h[0] & 0x10) | (h[1] & 0x0F); data_ns = (h[9] >> 4) & 7; }	// confirmed: blocks carry 2 extra octets
	else data_left = 0;
	if (data_left > 24) data_left = 0;
	data_len = 0;
	data_at = board_ticks();
	data_hold = data_left && (data_group || (dmr_my_id && data_dst == dmr_my_id));
}
dmr_sig_t dmr_sig;
char dmr_offer[64]; uint32_t dmr_offer_from, dmr_offer_seq;		// the Call app's signals: a private text "#WXC R" (ring), A (answer), D (decline), E (end)
static void msg_add(const char *t)
{
	dmr_cap.shown = 1;
	if (t[0] == '#' && t[1] == 'W' && t[2] == 'X' && t[3] == 'H' && t[4] == ' ') {	// a shared channel: kept until saved or replaced
		strncpy(dmr_offer, t + 5, sizeof dmr_offer - 1); dmr_offer[sizeof dmr_offer - 1] = 0; dmr_offer_from = data_src; dmr_offer_seq++;
		return;
	}
	if (t[0] == '#' && t[1] == 'W' && t[2] == 'X' && t[3] == 'C' && t[4] == ' ' && t[5]) {	// a call signal, not a message
		dmr_sig.src = data_src; dmr_sig.dst = data_dst; dmr_sig.kind = t[5]; dmr_sig.seq++;
		return;
	}
	if (dmr_nmsg == DMR_NMSG) { memmove(&dmr_msgs[0], &dmr_msgs[1], sizeof dmr_msgs[0] * (DMR_NMSG - 1)); dmr_nmsg--; }
	dmr_msg_t *m = &dmr_msgs[dmr_nmsg++];
	m->src = data_src; m->dst = data_dst; m->group = (uint8_t)data_group; m->mine = 0; m->unread = 1; m->st = 0; m->at = dmr_clock_min;
	strncpy(m->text, t, sizeof m->text - 1); m->text[sizeof m->text - 1] = 0;
	dmr_msg_seq++;
	if (inbox_add) { char c[12]; uint32_t v = data_src; int n = 0; char r[12]; do { r[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 10); for (int i = 0; i < n; i++) c[i] = r[n - 1 - i]; c[n] = 0; inbox_add(IN_DMR, c, m->text); }	// (EA7JRS: the sender's ID)
}
static void text16(const uint8_t *p, int n, int le, char *o, int max)	// UTF-16 to ASCII ('?' outside it)
{
	int k = 0;
	if (n >= 2 && ((p[0] == 0xFE && p[1] == 0xFF) || (p[0] == 0xFF && p[1] == 0xFE))) { le = p[0] == 0xFF; p += 2; n -= 2; }
	for (int i = 0; i + 1 < n && k < max - 1; i += 2) {
		unsigned c = le ? (unsigned)(p[i] | p[i + 1] << 8) : (unsigned)(p[i] << 8 | p[i + 1]);
		if (!c) break;
		o[k++] = (char)(c >= 32 && c < 127 ? c : '?');
	}
	o[k] = 0;
}
// 1.5 (GitHub #75: "a sender notification without the message"): a text in UTF-16 found wherever it starts, in either
// byte order: the longest run of printable characters, as pairs with a zero byte on one side. Baofeng's, Hytera's and
// Motorola's own formats put headers of their own before it (a request ID, addresses, a sequence octet), which the
// fixed offsets read as the text: one octet off, every character came out wrong
static int text_run(const uint8_t *p, int n, char *o, int max)
{
	int best = 0, bo = 0, bl = 0;
	for (int le = 1; le >= 0; le--)		// (a tie: little-endian, Hytera's and Motorola's: one octet off, a run reads
						// the same text but for its ends, where the wrong order takes in a checksum octet)
		for (int s = 0; s < 2; s++) {
			int run = 0, at = s;
			for (int i = s; i + 1 < n; i += 2) {
				unsigned c = le ? (unsigned)(p[i] | p[i + 1] << 8) : (unsigned)(p[i] << 8 | p[i + 1]);
				int ok = (c >= 32 && c < 127) || c == 10 || c == 13 || (c >= 0xA0 && c < 0x100);
				if (ok) { if (!run) at = i; run++; if (run > best) { best = run; bo = at; bl = le; } } else run = 0;
			}
		}
	if (best < 1) return 0;
	int k = 0;
	for (int i = 0; i < best && k < max - 1; i++) {
		const uint8_t *q = p + bo + 2 * i;
		unsigned c = bl ? (unsigned)(q[0] | q[1] << 8) : (unsigned)(q[0] << 8 | q[1]);
		if (c == 13 || c == 10) { if (k && o[k - 1] != ' ') o[k++] = ' '; continue; }	// (Motorola's start with CR LF)
		o[k++] = (char)(c < 127 ? c : '?');
	}
	while (k && o[k - 1] == ' ') k--;
	o[k] = 0;
	return k;
}
static void data_done(void)
{
	char t[64];
	int n = data_len - 4 - data_pad;			// the user octets
	dmr_cap.n = (uint16_t)data_len; for (int i = 0; i < data_len && i < (int)sizeof dmr_cap.pkt; i++) dmr_cap.pkt[i] = pkt[i];	// 1.6 (GitHub #75)
	int ok = n > 0 && crc32_dmr(pkt, data_len - 4) == (uint32_t)(pkt[data_len - 4] | pkt[data_len - 3] << 8 | pkt[data_len - 2] << 16 | (uint32_t)pkt[data_len - 1] << 24);
	// 1.7 (GitHub #75, Baofeng's "H-SMS"): defined short data with an answer asked can come in confirmed blocks (their
	// serial number and CRC-9 first, rate 3/4 here): read again without those two octets of each block
	if (!ok && data_dpf == 13 && data_ack && data_bsize > 2 && data_len % data_bsize == 0) {
		int k = 0;
		for (int b = 0; b < data_len / data_bsize; b++) for (int i = 2; i < data_bsize; i++) pkt[k++] = pkt[b * data_bsize + i];
		data_len = k; n = data_len - 4 - data_pad;
		ok = n > 0 && crc32_dmr(pkt, data_len - 4) == (uint32_t)(pkt[data_len - 4] | pkt[data_len - 3] << 8 | pkt[data_len - 2] << 16 | (uint32_t)pkt[data_len - 1] << 24);
	}
	if (!ok) { dmr_stats.bad_data++; dmr_cap.crc_bad = 1; dmr_cap.seq++; return; }
	dmr_cap.seq++;
	// 1.5: a confirmed packet to us: the sender waits for its acknowledgement (else it sends it again and says it
	// failed). The response header: DPF 1, the same SAP, to the sender from us, no blocks; class 0 type 1 (ACK) with
	// its N(S)
	int dup = 0;
	if ((data_dpf == 3 || (data_dpf == 13 && data_ack)) && !data_group && dmr_my_id && data_dst == dmr_my_id) {	// (1.7: short data asking for one too)
		uint8_t r[10] = { 0x01, (uint8_t)(data_sap << 4), 0, 0, 0, 0, 0, 0, 0x00, (uint8_t)(0 << 6 | 1 << 3 | (data_ns & 7)) };
		r[2] = (uint8_t)(data_src >> 16); r[3] = (uint8_t)(data_src >> 8); r[4] = (uint8_t)data_src;
		r[5] = (uint8_t)(dmr_my_id >> 16); r[6] = (uint8_t)(dmr_my_id >> 8); r[7] = (uint8_t)dmr_my_id;
		owe(r, 0x60);
		{ uint32_t c = crc32_dmr(pkt, data_len - 4) | 1;	// (a copy sent again: acknowledged, not shown twice; dmr_poll forgets it after 10 s)
		  dup = c == dd_c && data_src == dd_src;
		  dd_c = c; dd_src = data_src; dd_t = board_ticks(); }
	}
	int dport = -1; const uint8_t *u = 0; int un = 0;
	if (data_sap == 4 && n > 28 && (pkt[0] >> 4) == 4) {	// IPv4 / UDP
		int ihl = (pkt[0] & 15) * 4;
		if (pkt[9] != 17 || ihl + 8 > n) return;
		dport = pkt[ihl + 2] << 8 | pkt[ihl + 3];
		u = pkt + ihl + 8; un = n - ihl - 8;
	} else if (data_sap == 3 && n > 5 && !(pkt[3] & 0x80)) {	// 1.7 (GitHub #75, Baofeng's "D-SMS"): UDP with the IP and UDP
		// headers compressed (TS 102 361-3 7.2.4; RadioFoundry's dmr-data.md 11): IPv4 identification (2), SAID / DAID,
		// opcode + source port ID, opcode + destination port ID, then each port that has no ID (0) in full
		static const uint16_t pid[3] = { 5016, 5017, 4007 };	// IDs 1, 2 and 98 (MOTOTRBO's for TMS)
		int sp = pkt[3] & 0x7F, dp = pkt[4] & 0x7F, at = 5;
		if (!sp) at += 2;
		if (!dp) { if (at + 2 > n) return; dport = pkt[at] << 8 | pkt[at + 1]; at += 2; }
		else dport = dp == 1 ? pid[0] : dp == 2 ? pid[1] : dp == 98 ? pid[2] : 0x8000 | dp;
		u = pkt + at; un = n - at;
	}
	if (u && un >= 0) {
		if (dport == 4001) {			// LRRP (UDP 4001): 0x05 request, 0x07 response, 0x0D report
			if (un >= 2 && u[0] == 0x05) {	// 1.8-homestead11/14: LRRP Immediate Location Request (Fleet Guard gated)
				if (!dup && !data_group && dmr_my_id && data_dst == dmr_my_id && data_src && data_src != dmr_my_id) {
					uint32_t now = board_ticks();
					if (!farm_guard_allow_data(data_src, 0, 0, enc_farm_ch(), dmr_diag.lvl, now / TICK_MS)) return;
					if (!gps_rep_to && (!gps_rep_sent || now - gps_rep_last_t >= 5000u * TICK_MS)) {
						if (un >= 8 && u[2] == 0x22 && u[3] == 0x04) memcpy(gps_rep_id, u + 4, 4);
						else { gps_rep_id[0] = 0; gps_rep_id[1] = 0; gps_rep_id[2] = 0; gps_rep_id[3] = 1; }
						gps_rep_to = data_src; gps_rep_at = now;
						data_touch();
					}
				}
				return;
			}
			int start = (un >= 8 && u[2] == 0x22 && u[3] == 0x04) ? 8 : 0;	// skip 4-byte Request ID so its bytes aren't misread as tokens
			int got_pos = 0;
			for (int i = start; i + 9 <= un; i++) if (u[i] == 0x51 || u[i] == 0x54 || u[i] == 0x55) {
				uint32_t la = (uint32_t)u[i + 1] << 24 | u[i + 2] << 16 | u[i + 3] << 8 | u[i + 4];
				int32_t lo = (int32_t)((uint32_t)u[i + 5] << 24 | u[i + 6] << 16 | u[i + 7] << 8 | u[i + 8]);
				int64_t lat = (int64_t)(la & 0x7FFFFFFF) * 9000000 / 0x80000000LL; if (la & 0x80000000u) lat = -lat;
				int64_t lon = (int64_t)lo * 18000000 / 0x80000000LL;
				pos_add(data_src, (int32_t)lat, (int32_t)lon);
				got_pos = 1;
				break;
			}
			if (un >= 2 && u[0] == 0x07 && !data_group && dmr_my_id && data_dst == dmr_my_id && data_src) {
				if (got_pos) ev('G', data_src);
				else {
					for (int i = start; i + 2 <= un; i++) if (u[i] == 0x37 && u[i + 1] != 0) { ev('N', data_src); break; }
				}
			}
			return;
		}
		if (dport == 4002) {			// 1.8-homestead12..19: Farm Suite DMR data + Mesh/SmartRelay (WXM/WXN), Rally (WXV), Stun/Wipe (WXZ)
			uint32_t phy_src = data_src;
			// 1.8-homestead19e: take the Fleet Settings Check trailer off before the packet goes on to its handler or the mesh
			if (un >= FC_TRAIL + 5 && u[0] == 'W' && u[1] == 'X' && u[2] != 'M' && u[2] != 'K' &&
			    fc_is_trailer && fc_is_trailer(u, un)) {
				un -= FC_TRAIL;
				int peer = farm_fleet_is_member(phy_src);
				if (peer >= 0 && phy_src != dmr_my_id && (data_group || (dmr_my_id && data_dst == dmr_my_id)) &&
				    farm_fleet_is_trusted(phy_src) && !fc_rxready) {
					memcpy(fc_rxq, u + un, 9); fc_rxpeer = (uint8_t)peer; fc_rxready = 1;
				}
			}
			if (phy_src && phy_src != dmr_my_id && farm_fleet_is_member(phy_src) >= 0) {
				farm_nbr_note_rx(phy_src, dmr_diag.lvl, 0, -1, board_ticks() / TICK_MS);
			}
			uint32_t eff_src = data_src, eff_dst = data_dst;
			int eff_group = data_group, from_mesh = 0, mesh_allow_fwd = 1;
			uint8_t mesh_hops = 0, rx_via_slot = 0;
			const uint8_t *mu = u; int mun = un;
			if (eff_src && eff_src != dmr_my_id && mun >= 18 && mu[0] == 'W' && mu[1] == 'X' && mu[2] == 'M') {
				uint8_t mflags = mu[3];
				if (mflags & 2u) {	// WXM Delivery Receipt (18 B)
					uint32_t mnonce = (uint32_t)mu[4] << 24 | (uint32_t)mu[5] << 16 | (uint32_t)mu[6] << 8 | mu[7];
					uint8_t mpay[8]; memcpy(mpay, mu + 8, 8);
					int kslot = 0;
					int aok = crypt_farm_open_ex(eff_src, mnonce, mflags, mpay, 8, mu + 16, &kslot) && (mflags & 1u);
					if (aok && farm_fleet_is_trusted(eff_src)) {
						if (kslot == 2) dmr_key_adopted_flag = 1;
						uint32_t rmid = (uint32_t)mpay[0] << 24 | (uint32_t)mpay[1] << 16 | (uint32_t)mpay[2] << 8 | mpay[3];
						uint32_t rdst = (uint32_t)mpay[4] << 16 | (uint32_t)mpay[5] << 8 | mpay[6];
						uint8_t rhops = (uint8_t)(mpay[7] & 0x0Fu);
						uint8_t rvia  = (uint8_t)((mpay[7] >> 4) & 0x0Fu);
						if (rdst == dmr_my_id) farm_mesh_on_receipt_ex(eff_src, rmid, rvia, (int8_t)dmr_diag.lvl);
						else if (farm_mesh_is_on() && rhops > 1 && !farm_mesh_seen_or_add(eff_src, mnonce)) {
							farm_mesh_enqueue(eff_src, rdst, 0, mnonce, (uint8_t)(rhops - 1), 0, 0, mu, 18, board_ticks());
						}
						data_touch();
					}
					return;
				} else if (mun >= 20) {	// WXM Relay Envelope (optional directed relay_id when mflags & 8)
					uint8_t hops = mu[4];
					uint32_t osrc = (uint32_t)mu[5] << 16 | (uint32_t)mu[6] << 8 | mu[7];
					uint32_t odst = (uint32_t)mu[8] << 16 | (uint32_t)mu[9] << 8 | mu[10];
					uint32_t mid  = (uint32_t)mu[11] << 24 | (uint32_t)mu[12] << 16 | (uint32_t)mu[13] << 8 | mu[14];
					uint8_t ilen  = mu[15];
					uint32_t named_relay = 0;
					if ((mflags & 8u) && 19 + (int)ilen <= mun) {
						named_relay = (uint32_t)mu[16 + ilen] << 16 | (uint32_t)mu[17 + ilen] << 8 | mu[18 + ilen];
					}
					farm_mesh_on_heard_relay(osrc, mid);
					if (!osrc || osrc == dmr_my_id || ilen < 5 || 16 + (int)ilen > mun) return;
					if (farm_mesh_seen_or_add(osrc, mid)) return;
					if (named_relay && named_relay != dmr_my_id) mesh_allow_fwd = 0;
					if (phy_src != osrc) {
						int ps = farm_fleet_is_member(phy_src);
						if (ps >= 0) rx_via_slot = (uint8_t)(ps + 1);
					}
					eff_src = osrc; eff_dst = odst; eff_group = (mflags & 4u) != 0;
					from_mesh = 1; mesh_hops = hops;
					u = mu + 16; un = ilen;
					data_src = eff_src; data_dst = eff_dst; data_group = eff_group;
					dup = 0;
				}
			}
			int for_me = (!eff_group && dmr_my_id && eff_dst == dmr_my_id);
			int mesh_ok = 0, mesh_is_dist = 0, mesh_is_dur = 0, mesh_is_ack = 0;
			uint32_t mesh_mid = 0;
			if (data_src && data_src != dmr_my_id && un >= 5 && u[0] == 'W' && u[1] == 'X') {
				if (for_me && u[2] == 'B' && un >= 6) {
					uint8_t cmd = u[3];
					// #327: only a trusted fleet member may start the find beacon. Legacy WXB has no authentication, on any channel.
					if (cmd == 1 && !dup && farm_fleet_is_trusted(data_src)) { farm_ev_push('B', data_src, 1, 0); data_touch(); }
					else if (cmd == 2 && !dup) { farm_ev_push('b', data_src, 2, 0); data_touch(); }
					else if (cmd == 3) { farm_ev_push('P', data_src, 3, 0); data_touch(); }
				} else if (for_me && u[2] == 'S' && un >= 23 && u[3] == 0x14) {	// 1.8-homestead17: AES Speed Watch alert
					uint8_t flags = u[4];
					uint32_t nonce = (uint32_t)u[5] << 24 | (uint32_t)u[6] << 16 | (uint32_t)u[7] << 8 | u[8];
					uint8_t pay[12]; memcpy(pay, u + 9, 12);
					if (!dup) {
						int aok = crypt_farm_open(data_src, nonce, flags, pay, 12, u + 21) && (flags & 1);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
							uint8_t got_gps = 0;
							int32_t la = 0, lo = 0;
							if (pay[2]) {
								la = (int32_t)((uint32_t)pay[4] << 24 | (uint32_t)pay[5] << 16 | (uint32_t)pay[6] << 8 | pay[7]);
								lo = (int32_t)((uint32_t)pay[8] << 24 | (uint32_t)pay[9] << 16 | (uint32_t)pay[10] << 8 | pay[11]);
								if (la >= -9000000 && la <= 9000000 && lo >= -18000000 && lo <= 18000000) { pos_add(data_src, la, lo); got_gps = 1; }
							}
							farm_ev_push_ex('V', data_src, pay[0], got_gps, 0, pay[1], pay[3], la, lo);
							data_touch();
						}
					}
				} else if (for_me && u[2] == 'S' && un >= 6) {
					uint8_t code = u[3], seq = u[4], flags = u[5];
					uint8_t got_gps = 0, spd = 0, hdg = 0xFF;
					int pos_end = 6;
					if ((flags & 1) && un >= 14) {
						int32_t la = (int32_t)((uint32_t)u[6] << 24 | (uint32_t)u[7] << 16 | (uint32_t)u[8] << 8 | u[9]);
						int32_t lo = (int32_t)((uint32_t)u[10] << 24 | (uint32_t)u[11] << 16 | (uint32_t)u[12] << 8 | u[13]);
						if (la >= -9000000 && la <= 9000000 && lo >= -18000000 && lo <= 18000000) {
							pos_add(data_src, la, lo);
							got_gps = 1;
						}
						pos_end = 14;
					}
					if ((flags & 2) && un >= pos_end + 2) { spd = u[pos_end]; hdg = u[pos_end + 1]; pos_end += 2; }
					uint8_t bp = 0xFF, bw = 0;
					if ((flags & 4) && un >= pos_end + 1) farm_batt_unpack_byte(u[pos_end], &bp, &bw);
					if (!dup && code >= 1 && code <= 3) {
						if (got_gps && (flags & FARM_POS_FIXED)) got_gps |= 2;	// 1.8-homestead19d: fixed (Home) position
						farm_ev_push_ex('S', data_src, code, got_gps, 0, spd, hdg, 0, 0);
						dmr_farm_ev.batt_pct = bp; dmr_farm_ev.batt_weak = bw;
						uint32_t now = board_ticks();
						// #327: status ping replies only to trusted fleet members, on any channel
						if (farm_fleet_is_trusted(data_src) &&
						    !stat_ack_to && (!stat_ack_sent || now - stat_ack_last_t >= 3000u * TICK_MS)) {
							stat_ack_to = data_src; stat_ack_at = now;
							stat_ack_code = (uint8_t)(code | 0x80u); stat_ack_seq = seq;
						}
						data_touch();
					} else if (!dup && (code & 0x80u) && (code & 0x7Fu) >= 1 && (code & 0x7Fu) <= 3) {
						if (got_gps && (flags & FARM_POS_FIXED)) got_gps |= 2;	// 1.8-homestead19d
						farm_ev_push_ex('A', data_src, (uint8_t)(code & 0x7Fu), got_gps, 0, spd, hdg, 0, 0);
						data_touch();
					}
				} else if (for_me && u[2] == 'L' && un >= 5) {	// 1.8-homestead13/14: Silent Link Check (0x01/0x02 legacy, 0x11/0x12 AES-256 auth) & Echo (0x03)
					uint8_t cmd = u[3], seq = u[4];
					if (cmd == 1 && !dup) {
						uint32_t now = board_ticks();
						if (farm_guard_allow_data(data_src, 0, 0, enc_farm_ch(), dmr_diag.lvl, now / TICK_MS)) {
							if (!link_ack_to && (!link_ack_sent || now - link_ack_last_t >= 2000u * TICK_MS)) {
								int lv = dmr_diag.lvl;
								if (lv < -128) lv = -128;
								if (lv > -1) lv = -1;
								link_ack_to = data_src; link_ack_at = now;
								link_ack_seq = seq; link_ack_rssi = (int8_t)lv; link_ack_auth = 0;
								data_touch();
							}
						}
					} else if (cmd == 0x11 && !dup && un >= 14) {
						uint32_t now = board_ticks();
						uint8_t flags = u[4];
						uint32_t nonce = (uint32_t)u[5] << 24 | (uint32_t)u[6] << 16 | (uint32_t)u[7] << 8 | u[8];
						uint8_t pay[3]; memcpy(pay, u + 9, 3);
						int aok = crypt_farm_open(data_src, nonce, flags, pay, 3, u + 12) && (flags & 1);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, now / TICK_MS)) {
							if (!link_ack_to && (!link_ack_sent || now - link_ack_last_t >= 2000u * TICK_MS)) {
								int lv = dmr_diag.lvl;
								if (lv < -128) lv = -128;
								if (lv > -1) lv = -1;
								link_ack_to = data_src; link_ack_at = now;
								link_ack_seq = pay[0]; link_ack_rssi = (int8_t)lv; link_ack_auth = 1;
								data_touch();
							}
						}
					} else if (cmd == 0x12 && !dup && un >= 25) {
						uint32_t now = board_ticks();
						uint8_t flags = u[4];
						uint32_t nonce = (uint32_t)u[5] << 24 | (uint32_t)u[6] << 16 | (uint32_t)u[7] << 8 | u[8];
						int plen = (un >= 26) ? 15 : 14;
						uint8_t pay[15]; memcpy(pay, u + 9, (size_t)plen);
						int aok = crypt_farm_open(data_src, nonce, flags, pay, plen, u + 9 + plen) && (flags & 1);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, now / TICK_MS)) {
							uint8_t pseq = pay[0], pflg = pay[2], got_gps = 0;
							int8_t rem_rssi = (int8_t)pay[1];
							if (pflg & 1) {
								int32_t la = (int32_t)((uint32_t)pay[3] << 24 | (uint32_t)pay[4] << 16 | (uint32_t)pay[5] << 8 | pay[6]);
								int32_t lo = (int32_t)((uint32_t)pay[7] << 24 | (uint32_t)pay[8] << 16 | (uint32_t)pay[9] << 8 | pay[10]);
								if (la >= -9000000 && la <= 9000000 && lo >= -18000000 && lo <= 18000000) { pos_add(data_src, la, lo); got_gps = 1; }
							}
							uint8_t bp = 0xFF, bw = 0;
							if (pflg & 4) farm_batt_unpack_byte(pay[13], &bp, &bw);
							if (got_gps && (pflg & FARM_POS_FIXED)) got_gps |= 2;	// 1.8-homestead19d
							farm_ev_push_ex('L', data_src, pseq, got_gps, rem_rssi, pay[11], pay[12], 0, 0);
							dmr_farm_ev.batt_pct = bp; dmr_farm_ev.batt_weak = bw;
							if (plen >= 15 && (pflg & 8)) dmr_farm_ev.max_spd_mph = pay[14];
							data_touch();
						}
					} else if (cmd == 2 && !dup && un >= 7) {
						int8_t rem_rssi = (int8_t)u[5];
						uint8_t flags = u[6], got_gps = 0, spd = 0, hdg = 0xFF, bp = 0xFF, bw = 0;
						int pos_end = 7;
						if ((flags & 1) && un >= 15) {
							int32_t la = (int32_t)((uint32_t)u[7] << 24 | (uint32_t)u[8] << 16 | (uint32_t)u[9] << 8 | u[10]);
							int32_t lo = (int32_t)((uint32_t)u[11] << 24 | (uint32_t)u[12] << 16 | (uint32_t)u[13] << 8 | u[14]);
							if (la >= -9000000 && la <= 9000000 && lo >= -18000000 && lo <= 18000000) {
								pos_add(data_src, la, lo);
								got_gps = 1;
							}
							pos_end = 15;
						}
						if ((flags & 2) && un >= pos_end + 2) { spd = u[pos_end]; hdg = u[pos_end + 1]; pos_end += 2; }
						if ((flags & 4) && un >= pos_end + 1) farm_batt_unpack_byte(u[pos_end], &bp, &bw);
						if (got_gps && (flags & FARM_POS_FIXED)) got_gps |= 2;	// 1.8-homestead19d
						farm_ev_push_ex('L', data_src, seq, got_gps, rem_rssi, spd, hdg, 0, 0);
						dmr_farm_ev.batt_pct = bp; dmr_farm_ev.batt_weak = bw;
						data_touch();
					} else if (cmd == 3 && !dup && un >= 6) {
						farm_ev_push_ex('E', data_src, seq, 0, (int8_t)u[5], 0, 0xFF, 0, 0);
						data_touch();
					}
				} else if ((data_group || for_me) && u[2] == 'D' && un >= 22) {	// 1.8-homestead13: Encrypted Distress Burst / ACK
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[12];
					memcpy(pay, u + 8, 12);
					if (!dup) {
						int aok = crypt_farm_open(data_src, nonce, flags, pay, 12, u + 20);
						if (aok && farm_guard_allow_data(data_src, (flags & 1) != 0, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
						uint8_t seq = pay[0], got_gps = 0;
						if (pay[1]) {
							int32_t la = (int32_t)((uint32_t)pay[2] << 24 | (uint32_t)pay[3] << 16 | (uint32_t)pay[4] << 8 | pay[5]);
							int32_t lo = (int32_t)((uint32_t)pay[6] << 24 | (uint32_t)pay[7] << 16 | (uint32_t)pay[8] << 8 | pay[9]);
							if (la >= -9000000 && la <= 9000000 && lo >= -18000000 && lo <= 18000000 && (la || lo)) {
								pos_add(data_src, la, lo);
								got_gps = 1;
							}
						}
						farm_ev_push_ex((flags & 2) ? 'd' : 'D', data_src, seq, got_gps, (int8_t)(flags & 1), pay[10], pay[11], 0, 0);
						dmr_farm_ev.extra8 = (uint8_t)((flags & 4) ? 1 : 0);
						data_touch();
						} else if (!aok) { farm_guard_allow_data(data_src, 0, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS); }
					}
				} else if (for_me && u[2] == 'P' && un >= 20) {	// 1.8-homestead13: Encrypted Waypoint Share ("Send Pin")
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[10];
					memcpy(pay, u + 8, 10);
					if (!dup) {
						int aok = crypt_farm_open(data_src, nonce, flags, pay, 10, u + 18);
						if (aok && farm_guard_allow_data(data_src, (flags & 1) != 0, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
						uint8_t seq = pay[0], slot = pay[1];
						if (slot < 6) {
							if (!(flags & 2)) {
								int32_t la = (int32_t)((uint32_t)pay[2] << 24 | (uint32_t)pay[3] << 16 | (uint32_t)pay[4] << 8 | pay[5]);
								int32_t lo = (int32_t)((uint32_t)pay[6] << 24 | (uint32_t)pay[7] << 16 | (uint32_t)pay[8] << 8 | pay[9]);
								if (la >= -9000000 && la <= 9000000 && lo >= -18000000 && lo <= 18000000 && (la || lo)) {
									farm_ev_push_ex('W', data_src, slot, 1, (int8_t)(flags & 1), 0, 0xFF, la, lo);
									uint32_t now = board_ticks();
									if (!wp_ack_to && (!wp_ack_sent || now - wp_ack_last_t >= 2000u * TICK_MS)) {
										wp_ack_to = data_src; wp_ack_at = now;
										wp_ack_slot = slot; wp_ack_seq = seq;
									}
									data_touch();
								}
							} else {
								farm_ev_push_ex('w', data_src, slot, 0, (int8_t)(flags & 1), 0, 0xFF, 0, 0);
								data_touch();
							}
						}
						} else if (!aok) { farm_guard_allow_data(data_src, 0, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS); }
					}
				} else if (for_me && u[2] == 'H' && un >= 14) {	// 1.8-homestead14: Authenticated Live Homing GPS Ping/Reply
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint32_t now = board_ticks();
					if (!(flags & 2) && !dup) {	// Homing GPS request (14 B)
						uint8_t pay[4]; memcpy(pay, u + 8, 4);
						int aok = crypt_farm_open(data_src, nonce, flags, pay, 4, u + 12) && (flags & 1);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, now / TICK_MS)) {
							if (!hom_ack_to && (!hom_ack_sent || now - hom_ack_last_t >= 2000u * TICK_MS)) {
								hom_ack_to = data_src; hom_ack_at = now; hom_ack_seq = pay[0];
								data_touch();
							}
						}
					} else if ((flags & 2) && !dup && un >= 22) {	// Homing GPS reply (22 B)
						uint8_t pay[12]; memcpy(pay, u + 8, 12);
						int aok = crypt_farm_open(data_src, nonce, flags, pay, 12, u + 20) && (flags & 1);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, now / TICK_MS)) {
							uint8_t got_gps = 0; int32_t la = 0, lo = 0;
							if (pay[1]) {
								la = (int32_t)((uint32_t)pay[2] << 24 | (uint32_t)pay[3] << 16 | (uint32_t)pay[4] << 8 | pay[5]);
								lo = (int32_t)((uint32_t)pay[6] << 24 | (uint32_t)pay[7] << 16 | (uint32_t)pay[8] << 8 | pay[9]);
								if (la >= -9000000 && la <= 9000000 && lo >= -18000000 && lo <= 18000000 && (la || lo)) {
									pos_add(data_src, la, lo);
									got_gps = 1;
								}
							}
							if (got_gps && (pay[1] & 2)) got_gps |= 2;	// 1.8-homestead19d: fixed (Home) position
							farm_ev_push_ex('H', data_src, pay[0], got_gps, 0, pay[10], pay[11], la, lo);
							data_touch();
						}
					}
				} else if ((data_group || for_me) && u[2] == 'Q' && un >= 14) {	// 1.8-homestead17: Fleet Channel Move (WXQ)
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[4]; memcpy(pay, u + 8, 4);
					if (!dup) {
						int aok = crypt_farm_open(data_src, nonce, flags, pay, 4, u + 12) && (flags & 1);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
							uint8_t seq = pay[0], tgt = pay[1];
							if (tgt < FARM_CH_N) {
								if (flags & 2) {
									farm_ev_push_ex('q', data_src, tgt, 0, 0, 0, 0xFF, 0, 0);
									dmr_farm_ev.extra8 = seq;
								} else {
									farm_ev_push_ex('Q', data_src, tgt, 0, 0, 0, 0xFF, 0, 0);
									dmr_farm_ev.extra8 = seq;
									uint32_t now = board_ticks();
									if (!farm_emcon_is_on() && !move_ack_to && (!move_ack_sent || now - move_ack_last_t >= 2000u * TICK_MS)) {
										move_ack_to = data_src; move_ack_at = now;
										move_ack_seq = seq; move_ack_tgt = tgt;
									}
								}
								data_touch();
							}
						}
					}
				} else if ((data_group || for_me) && u[2] == 'R' && un >= 26) {	// 1.8-homestead17: Range HOT/COLD + Firing Fan (WXR)
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[16]; memcpy(pay, u + 8, 16);
					if (!dup) {
						int aok = crypt_farm_open(data_src, nonce, flags, pay, 16, u + 24) && (flags & 1);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
							uint8_t seq = pay[0], dist_idx = pay[1], half_deg = pay[2], has_gps = pay[3];
							uint16_t brg = (uint16_t)((uint16_t)pay[4] << 8 | pay[5]);
							int32_t la = (int32_t)((uint32_t)pay[6] << 24 | (uint32_t)pay[7] << 16 | (uint32_t)pay[8] << 8 | pay[9]);
							int32_t lo = (int32_t)((uint32_t)pay[10] << 24 | (uint32_t)pay[11] << 16 | (uint32_t)pay[12] << 8 | pay[13]);
							uint16_t dist_m = (uint16_t)((uint16_t)pay[14] << 8 | pay[15]);
							if (flags & 8) {
								farm_ev_push_ex('F', data_src, seq, 0, 0, 0, 0xFF, la, lo);
								dmr_farm_ev.extra16 = dist_m;
							} else if (flags & 2) {
								farm_ev_push_ex('r', data_src, seq, 0, 0, 0, 0xFF, 0, 0);
							} else {
								uint8_t got_gps = 0;
								if (has_gps && la >= -9000000 && la <= 9000000 && lo >= -18000000 && lo <= 18000000) {
									pos_add(data_src, la, lo);
									got_gps = 1;
								}
								farm_ev_push_ex('R', data_src, (uint8_t)((flags & 4) ? 1 : 0), got_gps, (int8_t)dist_idx, 0, 0xFF, la, lo);
								dmr_farm_ev.extra8 = half_deg;
								dmr_farm_ev.extra16 = brg;
							}
							data_touch();
						}
					}
				} else if ((data_group || for_me) && u[2] == 'G' && un >= 14) {	// 1.8-homestead18: Fleet Go Dark / Go Light (WXG)
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[4]; memcpy(pay, u + 8, 4);
					if (!dup) {
						int kslot = 0;
						int aok = crypt_farm_open_ex(data_src, nonce, flags, pay, 4, u + 12, &kslot) && (flags & 1u);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
							if (kslot == 2) dmr_key_adopted_flag = 1;
							uint8_t seq = pay[0];
							if (flags & 2u) {
								farm_ev_push_ex('g', data_src, 0, 0, 0, 0, 0xFF, 0, 0);
								dmr_farm_ev.extra8 = seq;
								mesh_is_ack = 1;
							} else {
								int go_light = (flags & 4u) != 0;
								int silent = (flags & 8u) != 0;
								int want_ack = 0;
								if (farm_godark_on_cmd(data_src, seq, go_light, silent, &want_ack)) {
									farm_ev_push_ex('G', data_src, (uint8_t)((go_light ? 1 : 0) | (silent ? 2 : 0)), 0, 0, 0, 0xFF, 0, 0);
									dmr_farm_ev.extra8 = seq;
									if (want_ack) {
										uint32_t now = board_ticks();
										if (!gd_ack_to && (!gd_ack_sent || now - gd_ack_last_t >= 2000u * TICK_MS)) {
											gd_ack_to = data_src; gd_ack_at = now;
											gd_ack_seq = seq; gd_ack_light = (uint8_t)go_light;
										}
									}
								}
							}
							mesh_ok = 1; mesh_mid = nonce;
							data_touch();
						}
					}
				} else if ((data_group || for_me) && u[2] == 'E' && un >= 14) {	// 1.8-homestead19: Base NOAA WX Alert (WXE)
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[4]; memcpy(pay, u + 8, 4);
					if (!dup) {
						int kslot = 0;
						int aok = crypt_farm_open_ex(data_src, nonce, flags, pay, 4, u + 12, &kslot) && (flags & 1u);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
							if (kslot == 2) dmr_key_adopted_flag = 1;
							farm_wx_on_alert(data_src, pay[0], pay[1]);
							mesh_ok = 1; mesh_mid = nonce;
							data_touch();
						}
					}
				} else if ((data_group || for_me) && u[2] == 'K' && un >= 12 && un <= 58) {	// 1.8-homestead18: OTA Rekey (WXK)
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					int plen = un - 10;
					uint8_t pay[48]; memcpy(pay, u + 8, (size_t)plen);
					if (!dup) {
						int kslot = 0;
						int aok = crypt_farm_open_ex(data_src, nonce, flags, pay, plen, u + 8 + plen, &kslot) && (flags & 1u);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
							if (kslot == 2) dmr_key_adopted_flag = 1;
							uint8_t sub = pay[0];
							if (sub == 1 && for_me && plen >= 39) {
								if (farm_rekey_on_offer(data_src, pay[1], pay[2], pay[3], pay + 4, pay + 7)) {
									rk_ack_to = data_src; rk_ack_at = board_ticks();
									rk_ack_sess = pay[1]; rk_ack_slot = pay[2]; rk_ack_kid = pay[3];
									rk_ack_kcv[0] = pay[4]; rk_ack_kcv[1] = pay[5];
								}
							} else if (sub == 2 && for_me && plen >= 6) {
								farm_rekey_on_offer_ack(data_src, pay[1], pay + 4);
								mesh_is_ack = 1;
							} else if (sub == 3 && plen >= 8) {
								farm_rekey_on_commit(data_src, pay[1], pay[2], pay[3], pay[4], pay + 5);
							} else if (sub == 4 && plen >= 2) {
								farm_rekey_on_abort(data_src, pay[1]);
							}
							mesh_ok = 1; mesh_mid = nonce;
							data_touch();
						}
					}
				} else if ((data_group || for_me) && u[2] == 'N' && un >= 18) {	// 1.8-homestead19: Neighbor & Parked/Base Relay Beacon (WXN)
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[8]; memcpy(pay, u + 8, 8);
					if (!dup) {
						int kslot = 0;
						int aok = crypt_farm_open_ex(data_src, nonce, flags, pay, 8, u + 16, &kslot) && (flags & 1u);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
							if (kslot == 2) dmr_key_adopted_flag = 1;
							uint32_t now_ms = board_ticks() / TICK_MS;
							int role = (int)(pay[1] & 3u);
							farm_nbr_note_rx(data_src, dmr_diag.lvl, pay[0], role, now_ms);
							farm_nbr_note_report(data_src, pay[0], role, (const int8_t *)(pay + 2), now_ms);
							data_touch();
						}
					}
				} else if ((data_group || for_me) && u[2] == 'V' && un >= 22) {	// 1.8-homestead19: Rally Recall (WXV)
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[12]; memcpy(pay, u + 8, 12);
					if (!dup) {
						int kslot = 0;
						int aok = crypt_farm_open_ex(data_src, nonce, flags, pay, 12, u + 20, &kslot) && (flags & 1u);
						if (farm_guard_allow_data(data_src, aok, nonce, enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS)) {
							if (kslot == 2) dmr_key_adopted_flag = 1;
							uint8_t sub = pay[0], seq = pay[1], wpi = pay[2], cmin = pay[3];
							int32_t la = (int32_t)((uint32_t)pay[4] << 24 | (uint32_t)pay[5] << 16 | (uint32_t)pay[6] << 8 | pay[7]);
							int32_t lo = (int32_t)((uint32_t)pay[8] << 24 | (uint32_t)pay[9] << 16 | (uint32_t)pay[10] << 8 | pay[11]);
							if (sub == 1) {
								int want_ack = 0;
								if (farm_rally_on_cmd(data_src, seq, wpi, cmin, la, lo, &want_ack)) {
									if (want_ack && !rally_ack_to) {
										rally_ack_to = data_src; rally_ack_seq = seq; rally_ack_at = board_ticks();
									}
								}
							} else if (sub >= 2 && sub <= 4) {
								farm_rally_on_status(data_src, seq, (uint8_t)(sub - 1u));
								mesh_is_ack = 1;
							} else if (sub == 5) {
								farm_rally_on_stand_down(data_src, seq);
							}
							mesh_ok = 1; mesh_mid = nonce;
							data_touch();
						}
					}
				} else if ((data_group || for_me) && u[2] == 'Z' && un >= 22) {	// 1.8-homestead19: Stun / Wipe / Untrust (WXZ)
					uint8_t flags = u[3];
					uint32_t nonce = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
					uint8_t pay[12]; memcpy(pay, u + 8, 12);
					if (!dup) {
						int kslot = 0;
						int aok = crypt_farm_open_ex(data_src, nonce, flags, pay, 12, u + 20, &kslot) && (flags & 1u);
						if (aok && farm_fleet_is_member(data_src) >= 0) {
							if (kslot == 2) dmr_key_adopted_flag = 1;
							uint8_t act = pay[0];
							uint32_t tid = (uint32_t)pay[1] << 16 | (uint32_t)pay[2] << 8 | pay[3];
							uint32_t ctr = (uint32_t)pay[4] << 24 | (uint32_t)pay[5] << 16 | (uint32_t)pay[6] << 8 | pay[7];
							if (act == FARM_SEC_ACT_ACK && for_me) {
								farm_sec_on_ack(data_src, pay[8], ctr);
								mesh_is_ack = 1;
							} else if (act >= FARM_SEC_ACT_STUN && act <= FARM_SEC_ACT_RETRUST) {
								int want_ack = 0, do_wipe = 0;
								if (farm_sec_on_cmd(data_src, dmr_my_id, tid, act, ctr, pay + 8, &want_ack, &do_wipe)) {
									if (want_ack && !sec_ack_to) {
										sec_ack_to = data_src; sec_ack_act = act; sec_ack_ctr = ctr;
										sec_ack_wipe = (uint8_t)(do_wipe != 0); sec_ack_at = board_ticks();
									} else if (do_wipe) {
										dmr_sec_wipe_due = 1;
									}
								}
							}
							mesh_ok = 1; mesh_mid = nonce;
							data_touch();
						}
					}
				}
				if (!mesh_ok && farm_mesh_is_on() && farm_fleet_is_member(data_src) >= 0 && un <= FARM_MESH_MAX_INNER) {
					uint8_t t = u[2];
					if ((t == 'D' && un >= 22) || (t == 'Q' && un >= 14) || (t == 'R' && un >= 26) ||
					    (t == 'P' && un >= 20) || (t == 'H' && un >= 14) || (t == 'G' && un >= 14) ||
					    (t == 'K' && un >= 12 && un <= 58) || (t == 'V' && un >= 22) || (t == 'Z' && un >= 22) || (t == 'E' && un >= 14)) {
						uint8_t fl = u[3];
						uint32_t nn = (uint32_t)u[4] << 24 | (uint32_t)u[5] << 16 | (uint32_t)u[6] << 8 | u[7];
						int pl = un - 10;
						if (pl > 0 && pl <= 48 && (fl & 1u)) {
							uint8_t tmp[48]; memcpy(tmp, u + 8, (size_t)pl);
							int ks = 0;
							if (crypt_farm_open_ex(data_src, nn, fl, tmp, pl, u + 8 + pl, &ks)) {
								if (ks == 2) dmr_key_adopted_flag = 1;
								mesh_ok = 1; mesh_mid = nn;
								if (t == 'D') { mesh_is_dist = 1; mesh_is_dur = (fl & 4u) != 0; mesh_is_ack = (fl & 2u) != 0; }
								else if (t == 'Q' || t == 'P' || t == 'H' || t == 'G') mesh_is_ack = (fl & 2u) != 0;
							}
						}
					} else if ((t == 'S' && un >= 6) || (t == 'L' && un >= 5)) {
						// #327: legacy WXS/WXL are forwarded only for a trusted fleet sender, on any channel
						if (farm_fleet_is_trusted(data_src)) {
							mesh_ok = 1;
							if (t == 'S') {
								mesh_mid = ((uint32_t)'S' << 16) | ((uint32_t)u[3] << 8) | u[4];
								mesh_is_ack = (u[3] & 0x80u) != 0;
							} else {
								mesh_mid = ((uint32_t)'L' << 16) | ((uint32_t)u[3] << 8) | u[4];
								mesh_is_ack = (u[3] & 0x80u) != 0;
							}
						}
					}
				}
				if (mesh_ok && mesh_mid) {
					int already = from_mesh ? 0 : farm_mesh_seen_or_add(data_src, mesh_mid);
					if (!already) {
						uint8_t next_hops = from_mesh ? (uint8_t)(mesh_hops > 1 ? mesh_hops - 1 : 0) : farm_mesh_get_hops();
						if (farm_parked_is_base() && farm_bridge_is_on()) {
							int cur_ch = farm_freq_to_idx(rf.hz);
							if (cur_ch >= 0) farm_bridge_enqueue_data(data_src, data_dst, data_group, mesh_mid, mesh_is_dist, mesh_is_dur, u, (uint8_t)un, (uint8_t)cur_ch);
						}
						if (mesh_allow_fwd && (farm_mesh_is_on() || farm_parked_is_active()) && next_hops >= 1 && (!for_me || data_group)) {
							farm_mesh_enqueue(data_src, data_dst, data_group, mesh_mid, next_hops,
							                  mesh_is_dist, mesh_is_dur, u, (uint8_t)un, board_ticks());
						}
						if (for_me && farm_mesh_is_on() && !mesh_is_ack && !mesh_is_dur && !farm_emcon_is_on() && !mesh_rcpt_to) {
							mesh_rcpt_to = data_src; mesh_rcpt_at = board_ticks(); mesh_rcpt_id = mesh_mid; mesh_rcpt_via = rx_via_slot;
						}
					}
				}
			}
			return;
		}
		if (dport == 5016) {
			text16(u, un, 0, t, sizeof t);
			// 1.5: not ETSI's plain UTF-16BE (Hytera's header and UTF-16LE, a byte order mark...): the text where it is
			{ int L = (int)strlen(t), q = 0; for (int i = 0; i < L; i++) q += t[i] == '?';
			  if (!(t[0] == '#' && t[1] == 'W') && (L * 2 < un - 8 || q * 4 > L)) text_run(u, un, t, sizeof t); }
		} else if (dport == 4007 && un > 4) {		// TMS: 2-octet length, header, address size and address, then
			int hdr = u[2], al = u[3];		// the sequence number (bit 7: an octet more), then the text
			if ((hdr & 0x1F) != 0) return;		// an ACK, not text
			// 1.5: the sender asked for an acknowledgement (bit 6): owed to it (Motorola's radios say the text failed
			// without it), sent by dmr_reply_poll after the data's own
			if ((hdr & 0x40) && !data_group && dmr_my_id && data_dst == dmr_my_id && 4 + al < un) {
				tms_to = data_src; tms_at = board_ticks(); tms_seq = u[4 + al] & 0x1F;
				tms_hi = (u[4 + al] & 0x80) && 5 + al < un ? (uint8_t)((u[5 + al] >> 5) & 3) : 0;
			}
			if (!text_run(u + 3, un - 3, t, sizeof t)) return;	// 1.5: the UTF-16LE text wherever the header ends
		} else if (un >= 4) {				// 1.5: another port (a Hytera or Baofeng text): the UTF-16 in it, if any
			if (text_run(u, un, t, sizeof t) < 2) return;
		} else return;
		if (!dup) msg_add(t);
	} else if (data_sap == 10 && n > 0) {		// defined short data, by its format (1.7: TS 102 361-1 Table 9.50)
		int k = 0;
		if (data_dd == 0x13 || data_dd == 0x14 || data_dd == 0x15) text16(pkt, n, data_dd == 0x15, t, sizeof t);	// UTF-16 (BOM / BE / LE)
		else if (data_dd == 0x02) {		// 7-bit characters, packed (the bit padding says how many)
			int bits = n * 8 - (data_padbits & 7);
			for (int b = 0; b + 7 <= bits && k < (int)sizeof t - 1; b += 7) {
				int c = 0; for (int j = 0; j < 7; j++) c = c << 1 | ((pkt[(b + j) / 8] >> (7 - (b + j) % 8)) & 1);
				t[k++] = (char)(c >= 32 && c < 127 ? c : '?');
			}
			t[k] = 0;
		} else if (data_dd >= 0x02 && data_dd <= 0x12) {	// ISO 8859-x and UTF-8: the ASCII part
			for (int i = 0; i < n && k < (int)sizeof t - 1; i++) if (pkt[i]) t[k++] = (char)(pkt[i] >= 32 && pkt[i] < 127 ? pkt[i] : '?');
			t[k] = 0;
		} else if (text_run(pkt, n, t, sizeof t) < 2) {	// binary (0): Baofeng's and Hytera's own (a header, UTF-16LE); else 8-bit
			for (int i = 0; i < n && k < (int)sizeof t - 1; i++) if (pkt[i]) t[k++] = (char)(pkt[i] >= 32 && pkt[i] < 127 ? pkt[i] : '?');
			t[k] = 0;
		}
		if (t[0] && !dup) msg_add(t);
	}
}
static void data_block(const volatile uint8_t *b, int size)
{
	int off = data_dpf == 3 ? 2 : 0, len = size - off;	// confirmed blocks: serial number and CRC-9 first
	data_at = board_ticks();
	data_bsize = size;
	for (int i = 0; i < len && data_len < (int)sizeof pkt; i++) pkt[data_len++] = b[off + i];
	if (--data_left == 0) data_done();
}

// 1.5 (GitHub #75: private calls and checks from Baofeng's own firmware): the standard CSBKs another radio sends to
// ours by its ID (ETSI TS 102 361-2; the radio check and call alert forms as RadioFoundry's dmr-data.md gives them),
// octets 4-6 and 7-9 the two IDs. Answers are owed (owe), radio.c sends them
static void csbk_rx(const volatile uint8_t *d)
{
	int op = d[0] & 0x3F, fid = d[1];
	if (op != 0x3D) {			// 1.6 (GitHub #75): kept for Tools > DMR check (not the preambles before data)
		memmove(dmr_cap.csbk[1], dmr_cap.csbk[0], sizeof dmr_cap.csbk[0] * 2);
		for (int i = 0; i < 10; i++) dmr_cap.csbk[0][i] = d[i];
		if (dmr_cap.ncsbk < 3) dmr_cap.ncsbk++;
		dmr_cap.seq++;
	}
	uint32_t a = id24(d + 4), b = id24(d + 7);
	if (op == 0x3D && !fid && (d[2] & 0x80) && ((d[2] & 0x40) || (dmr_my_id && a == dmr_my_id))) data_touch();
	uint8_t r[10];
	if (!dmr_my_id) return;
	for (int i = 0; i < 10; i++) r[i] = d[i];
	switch (op) {
	case 0x04:				// UU_V_Req: a private call to us asks first ("No ACK" on its screen without an answer)
		if (fid || a != dmr_my_id) return;
		r[0] = 0x80 | 0x05; r[3] = 0x20;	// UU_Ans_Rsp, Proceed: to it, from us, the service options as asked
		r[4] = d[7]; r[5] = d[8]; r[6] = d[9];
		r[7] = (uint8_t)(dmr_my_id >> 16); r[8] = (uint8_t)(dmr_my_id >> 8); r[9] = (uint8_t)dmr_my_id;
		owe(r, 0x30); ev('C', b);
		return;
	case 0x1F:				// a call alert to us: shown, and acknowledged (Ack_Rsp, the IDs swapped)
		if ((fid && fid != 0x10) || a != dmr_my_id) return;	// 1.7 (GitHub #75): Motorola's FID too, answered with it
		r[0] = 0x80 | 0x20; r[4] = d[7]; r[5] = d[8]; r[6] = d[9];
		r[7] = (uint8_t)(dmr_my_id >> 16); r[8] = (uint8_t)(dmr_my_id >> 8); r[9] = (uint8_t)dmr_my_id;
		owe(r, 0x30); data_touch(); ev('L', b);
		return;
	case 0x20:				// our call alert acknowledged
		if (a == dmr_my_id) { data_touch(); ev('K', b); }
		return;
	case 0x24: {				// a radio check. Motorola's form (FID 0x10): 4-6 the checker, 7-9 the radio checked,
		int moto = fid == 0x10, req = moto ? !(d[3] & 0x80) : (d[3] & 0x80) != 0;	// asked with 00 in octet 3;
		uint32_t checked = moto ? b : a, checker = moto ? a : b;	// ETSI's (FID 0): 4-6 the radio checked, asked with 80
		if (req && checked == dmr_my_id) { r[3] ^= 0x80; owe(r, 0x30); ev('P', checker); }	// the answer: the request, bit 7 turned
		else if (!req && checker == dmr_my_id) { data_touch(); ev('Q', checked); }	// our check answered
		return;
	}
	}
}
static void deframe(void)
{
	uint32_t info = C7(0x390);
	int burst = (info >> 12) & 7, dtype = (info >> 8) & 15, bs = ((info >> 2) & 3) == 1;
	if (burst > 6) burst = 0;		// 1.1.3: voice bursts are A-F (1-6)
	// 1.1.3: a slot the chip can't use (no voice burst number, no data sync or a type past rate 1 data: RadioFoundry's
	// HRC7000_KIND_NONE) is not activity. While the chip keeps the timing of a sender that left (after a call, and after
	// our own direct transmission, rx_after_tx) it reports such a slot every 30 ms; they kept last_burst_t fresh, so
	// the call never timed out and the receiver never let go of that timing: the radio stayed "in call", the meter at
	// S9, and heard nobody else until it was turned off and on. Taken out before the TC is tracked, as RadioFoundry does
	// 1.2: still not activity for the call (it ends 1 s after the last voice, dmr_poll) and not the timeslot clock, but they
	// keep the receiver's timing again, as 1.1.2 did: letting it go after a call (1.1.3 test1) left the chip's transmit
	// slot clock waiting for another station, and the next PTT sent nothing until another radio keyed up
	// 1.3: they are not activity either (RadioFoundry's rx_resync): counted, they kept a left sender's timing forever
	// and the radio heard no new caller (a simplex hotspot's next call, or anyone after our own transmission)
	dmr_diag.deframes++;
	if (!burst && ((info & 3) != 2 || dtype > 10)) {
		dmr_stats.unusable++;
		dmr_diag.info_bad = info; dmr_diag.phase_bad = C7(0x128);
		if (!following) { following = 1; C7(0x408) = 0x40; last_burst_t = board_ticks(); }
		return;
	}
	dmr_diag.usable++;
	dmr_diag.info = info; dmr_diag.phase = C7(0x128); dmr_diag.err = C7(0x164);	// PHASE_OUT, RECV_INFO_COUNT
	track_tc(info);
	int crc_ok = (info & 0x7F000000u) == 0, slot = (info >> 19) & 1;
	// 1.1.2: a data burst only with a data sync (RX_TYPE_INFO b1:0 = 2) and a defined type, as RadioFoundry decodes it
	// (hrc7000_dmr_decode): a burst without one read as data type 0 (a PI header), and every call after it was muted as
	// "ENCRYPTED (no key)"
	if (!burst && ((info & 3) != 2 || dtype > 7)) crc_ok = 0;
	int ts = bs ? (int)((info >> 22) & 1) + 1 : 0;	// through a repeater: the CACH says which timeslot
	dmr_call.cc = (uint8_t)((info >> 4) & 15);
	last_burst_t = board_ticks();
	if (dmr_raw_rx) dmr_raw_rx(burst ? 0x100 | burst : dtype, burst ? VRAM : RXRAM, crc_ok, slot);
	if (!burst && (dtype == 3 || dtype == 4 || dtype == 5)) t3_rx(dtype, RXRAM, crc_ok, slot);	// Tier III control
	if (!following) { following = 1; C7(0x408) = 0x40; }
	if (burst) {
		if (want_ts && ts && ts != want_ts) return;	// the other timeslot
		if (voice_slot >= 0 && slot != voice_slot) return;	// direct mode: stay with the first caller's slot
		voice_slot = slot;
		dmr_call.ts = (uint8_t)ts;
		uint32_t n = vq_head - vq_tail;
		if (n >= VQ) { dmr_stats.lost++; return; }
		uint8_t *q = vq[vq_head % VQ];
		for (int i = 0; i < 27; i++) q[i] = VRAM[i];
		vqb[vq_head % VQ] = (uint8_t)burst;
		if (burst == 1) crypt_rx_burst_a(board_ticks() / TICK_MS);
		else crypt_rx_burst_v(burst, board_ticks() / TICK_MS);	// 1.8-homestead19d
		WX_SYNC(); vq_head++;			// 1.5 (PR #81): the slot written before it is handed over
		last_voice_t = board_ticks();
		dmr_stats.bursts++;
	} else if (dtype == 1 && crc_ok) {
		if (want_ts && ts && ts != want_ts) return;
		got_lc(RXRAM, 1);
		rx_lc_relayed = (uint8_t)((RXRAM[2] & 0x08) != 0);
		crypt_rx_new((RXRAM[2] & 0x40) != 0);	// a voice LC header: a new call (its PI header follows)
		voice_guard_checked = 0;
		voice_slot = slot;
	} else if (dtype == 0 && crc_ok) {		// a PI header: the call is encrypted (algorithm, key ID, MI)
		if (want_ts && ts && ts != want_ts) return;
		crypt_rx_pi(RXRAM);
		crypt_rx_pi_time(board_ticks() / TICK_MS);	// 1.8-homestead19d: fade-at-start rescue
		if (dmr_call.src) {
			farm_guard_note_voice(dmr_call.src, crypt_rx_state(), crypt_rx_mi(), enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS);
			voice_guard_checked = 1;
		}
	} else if (dtype == 6 && crc_ok) {		// a data header: a packet starts
		if (want_ts && ts && ts != want_ts) return;
		data_header(RXRAM);
	} else if ((dtype == 7 || dtype == 8 || dtype == 10) && data_left) {	// a block of it: rate 1/2, 3/4 (1.5), 1 (1.5)
		if (want_ts && ts && ts != want_ts) return;
		data_block(RXRAM, dtype == 8 ? 18 : dtype == 10 ? 24 : 12);
	} else if (dtype == 3 && crc_ok) {		// 1.5: a CSBK: a private call request, a radio check, a call alert
		if (want_ts && ts && ts != want_ts) return;
		csbk_rx(RXRAM);
	} else if (dtype == 2 && crc_ok) {
		if (want_ts && ts && ts != want_ts) return;
		dmr_call.active = 0; voice_slot = -1;
		crypt_rx_new(0);			// 1.1.2: the call's privacy state ends with it
		farm_vrelay_on_call_end();
		dmr_stats.terms++;
	}
}
static void sys_isr(void)
{
	uint32_t l;
	int guard = 8;
	dmr_diag.sys_ints++;
	while ((l = C7(0x398)) != 0 && guard--) {
		C7(0x3A0) = l;
		if ((l & 0x10060u) && !following && !stale_armed) { stale_armed = 1; stale_t = board_ticks(); }	// an abnormal slot
		if (l & 8) deframe();
		if (l & 4) {				// an embedded LC: late entry's caller, or a talker alias block
			int flco = RXRAM[0] & 0x3F;
			// 1.1.2: only with the chip's checksum flag clear (RX_TYPE_INFO b27, as RadioFoundry takes the late entry LC):
			// a damaged block set the privacy flag, and every later call stayed muted as "ENCRYPTED (no key)"
			int emb_ok = (C7(0x390) & (1u << 27)) == 0;
			// 1.1.3: a caller's LC opens a call (late entry) only with voice bursts in the last 390 ms: one left over in
			// the chip after a call opened it again, a second at a time
			if (emb_ok && flco >= 4 && flco <= 8) got_lc(RXRAM, 1);		// talker alias, GPS
			else if (emb_ok && !dmr_call.active && (flco == 0 || flco == 3) && board_ticks() - last_voice_t < 390u * TICK_MS) {
				rx_lc_relayed = (uint8_t)((RXRAM[2] & 0x08) != 0); crypt_rx_call((RXRAM[2] & 0x40) != 0); got_lc(RXRAM, 1);
			}
		}
	}
}

// ---- transmit ----
static const uint8_t silence[9] = { 0xB9, 0xE8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2A, 0x6B };	// the AMBE silence frame
#define TQ 24
static uint8_t tq[TQ][9];		// encoded frames waiting for bursts
static volatile uint32_t tq_head, tq_tail;
static uint8_t tx_lc[9];
static int tx_state, tx_n, parity, keyed;
static uint32_t key_t;
uint32_t dmr_rftx_n;		// 1.1.2 diag: RF TX interrupts while sending (each a burst keyed)
static void key_off(void) { rf_dmr_key(0); }
enum { T_HDR1, T_HDR2, T_HDR3, T_VOICE, T_TERM, T_DONE, T_WAKE1, T_WAKE2, T_WAKEWAIT, T_DATA, T_PI, T_RAW };
// the hotspot's bursts: whatever the host sends, as the chip takes it (dmr.h)
#define RQ 32
static struct { uint8_t type, len, d[27]; } rq[RQ];
static volatile uint32_t rq_h, rq_t;
static volatile int raw_end, raw_voice, raw_vi;
static uint8_t tx_pihdr[10], silence_bits[49]; static int tx_pi, tx_sf;
static uint8_t bt[40], bd[40][12];		// a data transmission's bursts: SEND_TYPE and payload
static int nb, bi, data_mode;
static int want_ts_tx = 1, tx_failed;

// Talker alias send (1.1): every other superframe's embedded LC is the next talker alias LC (header FLCO 4, then
// blocks FLCO 5-7), 8-bit ISO characters; the rest carry the voice LC as before
static uint8_t tas_lc[4][9]; static int tas_n;
static char tas_text[28];
void dmr_set_alias(const char *t) { int n = 0; while (t && t[n] && n < 27) { tas_text[n] = t[n]; n++; } tas_text[n] = 0; }
static void tas_build(void)
{
	int len = 0; while (tas_text[len]) len++;
	tas_n = 0;
	if (!len) return;
	uint8_t bits[217]; int nb = len * 8;
	for (int i = 0; i < 217; i++) bits[i] = i < nb ? (uint8_t)((tas_text[i / 8] >> (7 - i % 8)) & 1) : 0;
	for (int k = 0; k < 4; k++) for (int i = 0; i < 9; i++) tas_lc[k][i] = 0;
	tas_lc[0][0] = 0x04; tas_lc[0][2] = (uint8_t)(1 << 6 | (len & 31) << 1 | bits[0]);	// format 1 (8-bit ISO), length
	for (int i = 0; i < 48; i++) tas_lc[0][3 + i / 8] |= (uint8_t)(bits[1 + i] << (7 - i % 8));
	tas_n = 1;
	for (int k = 1; k < 4 && 49 + 56 * (k - 1) < nb; k++) {
		tas_lc[k][0] = (uint8_t)(0x04 + k);
		for (int i = 0; i < 56; i++) tas_lc[k][2 + i / 8] |= (uint8_t)(bits[49 + 56 * (k - 1) + i] << (7 - i % 8));
		tas_n = k + 1;
	}
}
static void lc_to_txram_from(const uint8_t *lc, int checksum)
{
	for (int i = 0; i < 9; i++) TXRAM[i] = lc[i];
	if (checksum) { unsigned s = 0; for (int i = 0; i < 9; i++) s += lc[i]; TXRAM[9] = (uint8_t)(s % 31); }
	else { TXRAM[9] = 0; TXRAM[10] = 0; TXRAM[11] = 0; }
}
static void lc_to_txram(int checksum) { lc_to_txram_from(tx_lc, checksum); }
static int wake_try, wait_ticks;
static volatile int tx_woke;	// the repeater answered a wake-up (radio.c says so once)
int dmr_tx_woke_take(void) { int w = tx_woke; tx_woke = 0; return w; }
static uint32_t txrx_last_burst(void);
static void tx_tick(void)
{
	if (keyed && board_ticks() - key_t >= 40u * TICK_MS) { key_off(); keyed = 0; }	// the timer missed
	if (tx_state == T_WAKE1 || tx_state == T_WAKE2) {	// BS_Dwn_Act CSBK in two slots running, own timing
		static const uint8_t csbk_hdr[7] = { 0xB8, 0, 0, 0, 0, 0, 0 };
		for (int i = 0; i < 7; i++) TXRAM[i] = csbk_hdr[i];
		TXRAM[7] = tx_lc[6]; TXRAM[8] = tx_lc[7]; TXRAM[9] = tx_lc[8];	// our ID
		C7(0x418) = 0x30; C7(0x408) = 0x80;
		tx_state = tx_state == T_WAKE1 ? T_WAKE2 : T_WAKEWAIT;
		if (tx_state == T_WAKEWAIT) wait_ticks = 0;
		return;
	}
	if (tx_state == T_WAKEWAIT) {			// listen for the repeater (the receiver following it)
		if (wait_ticks == 1) { C7(0x400) = 0xC4; C7(0x408) = 0xC00000; C7(0x408) = 0x40; tc_agree = 0; }
		else if (wait_ticks > 1) C7(0x408) = 0x40;
		if (tc_locked()) { C7(0x408) = 0; tx_state = data_mode ? T_DATA : T_HDR1; tx_woke = 1; return; }
		if (++wait_ticks > 20) {		// 600 ms: again, three times in all
			if (++wake_try >= 3) { tx_state = T_DONE; tx_failed = 1; C7(0x408) = 0; return; }
			C7(0x400) = 0xC3; tx_state = T_WAKE1;
		}
		return;
	}
	if (repeater) {
		// aligned to the repeater: arm a burst when the slot starting now is the other timeslot, so ours is next
		if ((uint8_t)(tc_est ^ 1) != (uint8_t)(want_ts_tx - 1)) { C7(0x408) = 0; return; }
	} else {
		parity ^= 1;
		if (!parity) { C7(0x408) = 0; return; }	// the other timeslot: idle
	}
	switch (tx_state) {
	case T_HDR1: case T_HDR2: case T_HDR3:
		lc_to_txram(0);
		C7(0x418) = 0x10;			// voice LC header
		C7(0x408) = 0x80;
		tx_state++;
		if (tx_state == T_VOICE && tx_pi) tx_state = T_PI;
		return;
	case T_PI:					// the PI header: algorithm, key ID, MI
		for (int i = 0; i < 10; i++) TXRAM[i] = tx_pihdr[i];
		C7(0x418) = 0x00; C7(0x408) = 0x80;
		tx_state = T_VOICE;
		return;
	case T_VOICE:
		if (tx_want_end && tx_n == 0) { tx_state = T_TERM; break; }	// end on a superframe edge
		if (tx_n == 0) {			// burst A carries the LC for the embedded copy (odd superframes: the talker alias)
			if (tas_n && !tx_pi && (tx_sf & 1)) lc_to_txram_from(tas_lc[(tx_sf >> 1) % tas_n], 1); else lc_to_txram(1);
		}
		{
			uint8_t v27[27];
			for (int f = 0; f < 3; f++) {		// the 49 bits (privacy onto them), then the FEC
				uint8_t bits[49];
				if (tq_head != tq_tail) { const uint8_t *s = tq[tq_tail % TQ]; for (int i = 0; i < 49; i++) bits[i] = (uint8_t)((s[i >> 3] >> (7 - (i & 7))) & 1); WX_SYNC(); tq_tail++; }
				else memcpy(bits, silence_bits, 49);
				crypt_tx_frame(bits, tx_sf, tx_n * 3 + f);
				ambe_encode(bits, v27 + 9 * f);
			}
			crypt_tx_late(v27, tx_sf, tx_n);
			for (int i = 0; i < 27; i++) VRAM[i] = v27[i];
			if (tx_n == 5) tx_sf++;
		}
		C7(0x418) = 0x08u + ((uint32_t)tx_n << 4);
		C7(0x408) = 0x80;
		tx_n = (tx_n + 1) % 6;
		dmr_stats.tx_bursts++;
		return;
	case T_DATA:					// the next burst of a data transmission
		if (bi >= nb) { tx_state = T_DONE; C7(0x408) = txrx_last_burst(); return; }	// 1.8-homestead19d: the last burst goes on air
		for (int i = 0; i < 12; i++) TXRAM[i] = bd[bi][i];
		C7(0x418) = bt[bi]; C7(0x408) = 0x80;
		bi++;
		dmr_stats.tx_bursts++;
		return;
	case T_RAW: {
		if (rq_h == rq_t) {
			if (raw_end) { tx_state = T_DONE; C7(0x408) = txrx_last_burst(); return; }	// 1.8-homestead19d
			if (raw_voice) {			// the host is late: a silent voice burst keeps the call up
				raw_vi = (raw_vi + 1) % 6;
				if (raw_vi == 0) lc_to_txram(1);
				for (int i = 0; i < 27; i++) VRAM[i] = silence[i % 9];
				C7(0x418) = 0x08u + ((uint32_t)raw_vi << 4); C7(0x408) = 0x80;
				return;
			}
			C7(0x408) = 0;				// nothing yet: an idle slot
			return;
		}
		int i = rq_t % RQ, t = rq[i].type;
		if (t >= 0x80) {				// voice burst t & 7 (0 = A)
			raw_vi = t & 7;
			if (raw_vi == 0) lc_to_txram(1);
			for (int k = 0; k < 27; k++) VRAM[k] = rq[i].d[k];
			C7(0x418) = 0x08u + ((uint32_t)raw_vi << 4);
			raw_voice = 1;
		} else {
			if (t == 1) { for (int k = 0; k < 9; k++) tx_lc[k] = rq[i].d[k]; raw_voice = 1; raw_vi = 5; }
			if (t == 2) raw_voice = 0;
			if (t == 1 || t == 2) lc_to_txram(0);
			else for (int k = 0; k < rq[i].len; k++) TXRAM[k] = rq[i].d[k];
			C7(0x418) = (uint32_t)t << 4;		}
		C7(0x408) = 0x80;
		WX_SYNC(); rq_t++;
		dmr_stats.tx_bursts++;
		return;
	}
	case T_DONE:					// voice: the tick at which the terminator goes on air
		C7(0x408) = txrx_last_burst();		// 1.8-homestead19d (a data / raw list wrote the same on its own end tick)
		txing = 0;
		return;
	}
	if (tx_state == T_TERM) {
		for (int i = 0; i < 27; i++) VRAM[i] = silence[i % 9];
		lc_to_txram(0);
		C7(0x418) = 0x20;			// terminator with LC
		C7(0x408) = 0x80;
		tx_state = T_DONE;
	}
}
static void t5_isr(void)
{
	(void)T5(0x0C); T5(0x08) = 0x04;	// acknowledged, stopped
	if (keyed) { key_off(); keyed = 0; }
}
static void rftx_isr(void)
{
	C7(0x3B0) = 4;
	if (!txing) return;
	uint32_t t0 = board_ticks();
	dmr_rftx_n++;
	rf_dmr_key(1); keyed = 1; key_t = t0;
	uint32_t e = (board_ticks() - t0) / 84u;	// the key-up's own time (the synthesizer check)
	T5(0x08) = 0x04;
	T5(0x00) = (BURST_OFF_US > e + 50u ? BURST_OFF_US - e : 50u) * 84u;
	(void)T5(0x0C);
	T5(0x08) = 0x01;			// on, free-running, interrupt unmasked: t5_isr stops it at the first expiry
}

static void ts_isr(void)
{
	C7(0x3B0) = 3;
	if (!new_slot()) return;
	if (txing) { dmr_diag.tx_ticks++; tx_tick(); return; }
	if (keyed && board_ticks() - key_t >= 40u * TICK_MS) { key_off(); keyed = 0; }	// 1.1.2: timer 5 ends bursts
	if (!following && !stale_armed) { stale_armed = 1; stale_t = t_tick; }
	// receive: the voice flag for the next slot while a call runs, so the chip refreshes the voice RAM
	int recent = board_ticks() - last_voice_t < 390u * TICK_MS || dmr_call.active;
	C7(0x408) = recent ? 0x8040 : 0x40;
}

// 1.7 (GitHub #168: "barely audible" on DMR networks): the mic's PCM reaches the AMBE+2 encoder about 13 dB under
// other makers' radios (RadioFoundry measured -31 dBFS of loud speech against -18; its DM-32 board adds 12 dB). P25
// has had +12 dB with the peak limiter since 1.1.2 (miclimit.h, header only); now the AMBE+2 modes too
#include "mbe/miclimit.h"
static miclimit_t mic_lim;
#define MIC_GAIN_Q8 511u	/* +6 dB (1.8, Discord "12 dB distortion": 1.7 had +12 dB, too hot for many; 1.6 had none) */
// ---- the mic, 80 samples every 10 ms ----
#define MQ 1024
static int16_t micq[MQ];
static volatile uint32_t mic_head, mic_tail;
// 1.8-homestead19d: stuck-PTT detector: board time of the last mic block above "near silence" on DMR transmit (0: none yet)
#define STUCK_MIC_DMR 400		// about -38 dBFS peak: quiet speech is well above, a pocket's rub and hiss below
volatile uint32_t dmr_mic_loud_t;
uint32_t dmr_mic_loud_age_ms(void) { uint32_t t = dmr_mic_loud_t; return !t ? 0xFFFFFFFFu : (board_ticks() - t) / TICK_MS; }
void dmr_mic_loud_reset(void) { dmr_mic_loud_t = 0; }
static void pcm_wr_isr(void)
{
	C7(0x3B0) = 0x10;
	if (!txing) return;
	int pk = c7_mic_pk;				// 1.5 (#76): the mic meter on digital transmit
	for (int i = 0; i < 80; i++) { int v = MIC[i]; micq[(mic_head + (uint32_t)i) & (MQ - 1)] = (int16_t)v; if (v < 0) v = -v; if (v > pk) pk = v; }
	c7_mic_pk = (uint16_t)(pk > 65535 ? 65535 : pk);
	if (pk >= STUCK_MIC_DMR) dmr_mic_loud_t = board_ticks() | 1u;	// 1.8-homestead19d: stuck-PTT detector (the UI's meter read clears c7_mic_pk)
	WX_SYNC(); mic_head += 80;
	if (mic_head - mic_tail > MQ) mic_tail = mic_head - MQ;
}

// ---- start, stop, restart ----
// 1.3 test5: every modem request still pending, dropped (RadioFoundry's gotchas 2.9, clear_requests): the interrupt
// controller acts on a request line rising, and a request left set keeps its line high, so that source never
// interrupts again: no slot ticks (nothing sent) or no bursts (nothing heard) until the radio left DMR. Not the PCM pair
static void clear_requests(void) { C7(0x3B0) = 7; C7(0x3A0) = C7(0x398); }
static void rx_restart(void)
{
	data_clear();
	clear_requests();			// the restart discards what they would report
	c7_dmr_cc(cur_cc, cc_any);		// (RadioFoundry writes the color code at every restart too)
	C7(0x100) = 0x80; C7(0x100) = 0x6E;	// 1.3: through FM, as every DMR entry (resets the chip's state machine)
	C7(0x388) = 0x02;			// burst F EMB from the chip
	C7(0x400) = repeater ? 0xC4 : 0xC0;	// passive timing; through a repeater the TX slots follow the receiver
	C7(0x404) = 0x00;
	C7(0x408) = 0xC00000;			// release the receive and transmit slot syncs
	C7(0x408) = 0x40;			// receive the next slot
	C7(0x404) = 0x05;
	following = 0; voice_slot = -1; stale_armed = 0;
	dmr_stats.restarts++;
}

// 1.1.2: after a direct-mode transmission, back to receive with the slot timing kept, as RadioFoundry's rx_hold: passive
// LAYER2, receive the next slot, no slot sync release. rx_restart released both syncs after every over, and the next
// over then got no slot ticks (nothing sent) until another station's bursts gave the chip a timing again
// 1.8-homestead19d (the idea of RadioFoundry #2472): on our own timing in direct mode, the receive slot sync is released as
// the last burst goes on air. From the key-up until our first burst switches the RF (about 27 ms) the receiver still hears
// the channel, and a sync taken there (noise, another station, the other radio keying at the same moment) starts receive
// slot timing that runs on unseen through our transmission. rx_after_tx keeps that timing, so a simplex reply that starts
// 25-125 ms after we unkey, at another phase, was not framed until the 150 ms restart. Nothing is heard from the last
// burst's start until it ends, so no sync of ours is lost. Only the receive sync (0x800000): the transmit slot sync stays,
// so the next over still gets its slot ticks. Through a repeater the timing is the repeater's: unchanged.
static uint32_t txrx_last_burst(void) { return repeater ? 0u : 0x800000u; }

static void rx_after_tx(void)
{
	if (repeater) { rx_restart(); return; }
	data_clear();
	C7(0x388) = 0x02;
	C7(0x400) = 0xC0;
	C7(0x408) = 0x40;
	voice_slot = -1;
	// 1.3: our timing kept for an answer, then released (RadioFoundry's rx_hold, POST_TX_HOLD 150 ms): kept for good
	// (1.2) the radio heard nobody after its own transmission until it left DMR
	following = 1; last_burst_t = board_ticks() - 240u * TICK_MS;
}

static int irq_ready;
void dmr_start(uint32_t rx_hz, int cc, int ts)
{
	uint32_t p = irq_off();
	irq_ready = 0;				// the physical layer (phy.c) may have had the vectors: always ours again
	if (!irq_ready) {
		irq_set(IRQ_MODEM_SYS, sys_isr);
		irq_set(IRQ_MODEM_TSTX, ts_isr);
		irq_set(IRQ_MODEM_TSRX, ts_isr);
		irq_set(IRQ_MODEM_RFTX, rftx_isr);
		irq_set(IRQ_PCM_WR, pcm_wr_isr);
		irq_set(IRQ_T5, t5_isr);
		irq_ready = 1;
	}
	want_ts = ts;
	rf_dmr(1, rx_hz);
	// 1.3 test6: the newer RF section's receive set-up, before the modem is told which way up its audio comes
	if (rf.section == 'B') { b_cur = dmr_bset >= 1 && dmr_bset <= 4 ? dmr_bset : 1; rf_dmr_b_set(b_cur <= 2, b_cur == 1 || b_cur == 4); }
	else b_cur = 0;
	dmr_diag.bset = b_cur;
	b_nosync_ms = b_quiet_ms = b_good = 0; b_use0 = dmr_diag.usable; b_t = board_ticks();
	// 1.3 test5: the newer RF section receives only the channel's color code (c7_dmr_cc says why); the classic one
	// every code, as before. Tools > DMR check can set either on both (dmr_cc_mode 1 the channel's, 2 every code)
	cur_cc = cc & 15;
	tc_agree = 0; rpt_t = board_ticks() - 1000u * TICK_MS;	// a new channel: no repeater heard yet
	cc_any = dmr_cc_mode == 2 || (dmr_cc_mode != 1 && rf.section != 'B');
	dmr_diag.any = (uint8_t)cc_any;
	c7_dmr_enter(cal_tx_center(), cal_modcal(rx_hz), cur_cc, cc_any);
	rx_restart();
	sys_seen = dmr_diag.sys_ints; sys_waiting = 0;	// the lost-request check starts over
	memset(&dmr_call, 0, sizeof dmr_call);
	rxg_n = 0;				// 1.1.3: the caller sets the channel's list after this, if it has one
	vq_head = vq_tail = 0;
	active = 1;
	irq_restore(p);
	irq_enable(IRQ_MODEM_SYS, 1); irq_enable(IRQ_MODEM_TSTX, 1); irq_enable(IRQ_MODEM_TSRX, 1);
	irq_enable(IRQ_MODEM_RFTX, 1); irq_enable(IRQ_PCM_WR, 1);
	T5(0x08) = 0x04; irq_enable(IRQ_T5, 1);
	voice_init();
	irq_on();
}

void dmr_stop(void)
{
	if (!active) return;
	if (txing) { txing = 0; if (keyed) { key_off(); keyed = 0; } }
	irq_enable(IRQ_MODEM_SYS, 0); irq_enable(IRQ_MODEM_TSTX, 0); irq_enable(IRQ_MODEM_TSRX, 0);
	irq_enable(IRQ_MODEM_RFTX, 0); irq_enable(IRQ_PCM_WR, 0);
	T5(0x08) = 0x04; irq_enable(IRQ_T5, 0);
	spk_on(0);
	c7_dmr_leave();
	rf_dmr(0, 0);
	active = 0;
	dmr_call.active = 0;
}
int dmr_active(void) { return active; }

int dmr_tx(int on, uint32_t tx_hz, int power, uint32_t dst, int group, uint32_t src)
{
	if (!active) return 0;
	if (on) {
		if (txing) return 1;
		if (rf.section == '-') return 0;
		if (!tx_policy_ok(tx_hz, 1)) return 0;
		spk_on(0);
		rf_dmr_tx_setup(tx_hz, power);
		tx_lc[0] = group ? 0x00 : 0x03; tx_lc[1] = 0; tx_lc[2] = dmr_emergency ? 0x80 : 0;
		if (crypt_tx_on()) { tx_lc[1] = 0x10; tx_lc[2] |= 0x40; }	// the privacy service option (Motorola FID)
		tx_pi = crypt_tx_on() && crypt_tx_begin(board_ticks() ^ src << 8, tx_pihdr, dst); tx_sf = 0;
		tas_build();
		ambe_decode(silence, silence_bits);
		tx_lc[3] = (uint8_t)(dst >> 16); tx_lc[4] = (uint8_t)(dst >> 8); tx_lc[5] = (uint8_t)dst;
		tx_lc[6] = (uint8_t)(src >> 16); tx_lc[7] = (uint8_t)(src >> 8); tx_lc[8] = (uint8_t)src;
		tq_head = tq_tail = 0; mic_head = mic_tail = 0; miclimit_reset(&mic_lim, MIC_GAIN_Q8);
		tx_state = T_HDR1; tx_n = 0; parity = 0; tx_want_end = 0;
		C7(0x080) |= 1u << 4;			// mic PCM to the CPU
		want_ts_tx = want_ts ? want_ts : 1; tx_failed = 0; wake_try = 0; data_mode = 0;
		uint32_t p = irq_off();
		if (!repeater) C7(0x400) = 0xC3;	// direct: active timing, we set the slot clock
		else if (!tc_locked()) { C7(0x400) = 0xC3; tx_state = T_WAKE1; }	// the repeater isn't heard: wake it
		else tx_woke = 1;			// up already: admitted at once (the OK beep, as RadioFoundry's talk permit)
		// (through a heard repeater no LAYER2 write: in 0xC4 the TX slots already follow it)
		C7(0x408) = 0;
		txing = 1; txk_t = board_ticks(); txk_try = 0;
		irq_restore(p);
		return 1;
	}
	if (!txing) return 0;
	tx_want_end = 1;
	for (uint32_t t0 = board_ticks(); txing && board_ticks() - t0 < 600u * TICK_MS;) dmr_poll();	// to the terminator
	txing = 0;
	if (keyed) { key_off(); keyed = 0; }
	C7(0x080) &= ~(1u << 4);
	rf_dmr_b_reset();			// 1.1.2: section B's receive set again
	{ uint32_t p = irq_off(); rx_after_tx(); irq_restore(p); }	// (1.3 test5: not with a slot interrupt in between)
	return 0;
}
int dmr_transmitting(void) { return txing; }

static void put24(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 16); p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)v; }
static uint16_t ip_sum(const uint8_t *p, int n, uint32_t s)
{
	for (int i = 0; i + 1 < n; i += 2) s += (uint32_t)(p[i] << 8 | p[i + 1]);
	if (n & 1) s += (uint32_t)p[n - 1] << 8;
	while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
	return (uint16_t)s;
}
// A UDP datagram (full IPv4 header, SAP 4) to a radio or a talk group, unconfirmed, after preamble CSBKs
static int send_udp_pre(uint32_t tx_hz, int power, uint32_t dst, int group, uint32_t src, uint16_t port, const uint8_t *data, int dlen, int pre);
static int send_udp(uint32_t tx_hz, int power, uint32_t dst, int group, uint32_t src, uint16_t port, const uint8_t *data, int dlen)
{
	return send_udp_pre(tx_hz, power, dst, group, src, port, data, dlen, 4);
}
// 1.7 (GitHub #75): texts and their acknowledgements go after 16 preamble CSBKs, as MOTOTRBO radios send them
// (RadioFoundry's dmr-data.md 5.1: BrandMeister answers only packets with many; a radio saving its battery wakes on them)
static int send_udp_pre(uint32_t tx_hz, int power, uint32_t dst, int group, uint32_t src, uint16_t port, const uint8_t *data, int dlen, int pre)
{
	if (!active || txing || rf.section == '-') return 0;
	if (!tx_policy_ok(tx_hz, 1)) return 0;
	static uint8_t ip[28 + 160];
	if (dlen > 160) dlen = 160;
	int n = 28 + dlen;
	int fc_add = 0;
	uint8_t fc_t[FC_TRAIL];
	if (port == 4002 && dlen >= 5 && dlen + FC_TRAIL <= 160 && data[0] == 'W' && data[1] == 'X' &&
	    src == dmr_my_id && farm_fleet_is_member(src) >= 0 && farm_check_opts && !(farm_check_opts() & 0x20) &&
	    radio_fc_sending_ok && radio_fc_sending_ok() && radio_fc_count && radio_fc_get && fc_encode) {
		uint8_t t = data[2];
		// Trailing bytes on these packets are ignored by older direct receivers. Leave mesh-relayed
		// authenticated packets, distress, security and rekey untouched (older relays read the MAC from the packet end).
		int eligible = t == 'N' || (t == 'S' && data[3] != 0x14) || (t == 'L' && data[3] != 0x12);
		if (eligible) {
			static uint8_t turn;
			int cnt = radio_fc_count();
			fc_chan_t c;
			if (cnt > 0 && radio_fc_get(turn % cnt, &c)) {
				fc_encode(&c, fc_t); fc_add = 1; turn++;
			}
		}
	}
	if (fc_add) n += FC_TRAIL;
	memset(ip, 0, sizeof ip);
	ip[0] = 0x45; ip[2] = (uint8_t)(n >> 8); ip[3] = (uint8_t)n; ip[5] = (uint8_t)(dmr_msg_seq + 1); ip[8] = 64; ip[9] = 17;
	ip[12] = 12; put24(ip + 13, src);
	ip[16] = group ? 225 : 12; put24(ip + 17, dst);
	uint16_t hs = ip_sum(ip, 20, 0); hs = (uint16_t)~hs; ip[10] = (uint8_t)(hs >> 8); ip[11] = (uint8_t)hs;
	uint8_t *u = ip + 20;
	u[0] = (uint8_t)(port >> 8); u[1] = (uint8_t)port; u[2] = (uint8_t)(port >> 8); u[3] = (uint8_t)port; u[4] = (uint8_t)((n - 20) >> 8); u[5] = (uint8_t)(n - 20);
	memcpy(u + 8, data, (size_t)dlen);
	if (fc_add) memcpy(u + 8 + dlen, fc_t, FC_TRAIL);
	{	// the UDP checksum over the pseudo header
		uint8_t ph[12] = { ip[12], ip[13], ip[14], ip[15], ip[16], ip[17], ip[18], ip[19], 0, 17, u[4], u[5] };
		uint32_t s = ip_sum(ph, 12, 0); s = ip_sum(u, n - 20, s);
		uint16_t cs = (uint16_t)~s; if (!cs) cs = 0xFFFF;
		u[6] = (uint8_t)(cs >> 8); u[7] = (uint8_t)cs;
	}
	// blocks: user octets, pad, CRC-32; the header; preamble CSBKs ahead
	int blocks = (n + 4 + 11) / 12, pad = blocks * 12 - 4 - n;
	static uint8_t pk[24 * 12];
	memset(pk, 0, sizeof pk);
	memcpy(pk, ip, (size_t)n);
	uint32_t c = crc32_dmr(pk, n + pad);
	pk[n + pad] = (uint8_t)c; pk[n + pad + 1] = (uint8_t)(c >> 8); pk[n + pad + 2] = (uint8_t)(c >> 16); pk[n + pad + 3] = (uint8_t)(c >> 24);
	if (pre < 1) pre = 1;
	if (pre > 16) pre = 16;
	nb = 0; bi = 0;
	for (int k = 0; k < pre; k++) {
		uint8_t *b = bd[nb]; memset(b, 0, 12);
		b[0] = 0xBD; b[2] = (uint8_t)(0x80 | (group ? 0x40 : 0)); b[3] = (uint8_t)(pre - k - 1 + 1 + blocks);
		put24(b + 4, dst); put24(b + 7, src);
		bt[nb++] = 0x30;
	}
	{
		uint8_t *b = bd[nb]; memset(b, 0, 12);
		b[0] = (uint8_t)((group ? 0x80 : 0) | ((pad & 0x10) ? 0x10 : 0) | 0x02);	// unconfirmed data
		b[1] = (uint8_t)(4 << 4 | (pad & 0x0F));					// SAP 4: IP
		put24(b + 2, dst); put24(b + 5, src);
		b[8] = (uint8_t)(0x80 | blocks); b[9] = 0;
		bt[nb++] = 0x60;
	}
	for (int k = 0; k < blocks; k++) { memcpy(bd[nb], pk + 12 * k, 12); bt[nb++] = 0x70; }
	// on the air: as a voice start, without the mic
	spk_on(0);
	rf_dmr_tx_setup(tx_hz, power);
	tx_lc[6] = (uint8_t)(src >> 16); tx_lc[7] = (uint8_t)(src >> 8); tx_lc[8] = (uint8_t)src;
	want_ts_tx = want_ts ? want_ts : 1; tx_failed = 0; wake_try = 0; data_mode = 1; parity = 0;
	tx_state = T_DATA;
	uint32_t p = irq_off();
	if (!repeater) C7(0x400) = 0xC3;
	else if (!tc_locked()) { C7(0x400) = 0xC3; tx_state = T_WAKE1; }
	C7(0x408) = 0;
	txing = 1; txk_t = board_ticks(); txk_try = 0;
	irq_restore(p);
	return 1;
}
// 1.5 (GitHub #75): a reply owed (csbk_rx, data_done), sent once the other radio has stopped (70 ms with nothing
// heard) and within 2 s of what asked for it: a CSBK twice in a row, a response header once. allowed 0 (Settings >
// DMR replies off, a receive-only channel, the cable's hotspot): dropped
static int send_reply(uint32_t tx_hz, int power, const uint8_t *b10, uint8_t type, int copies)
{
	if (!active || txing || rf.section == '-' || !tx_policy_ok(tx_hz, 1)) return 0;
	nb = 0; bi = 0;
	for (int k = 0; k < copies; k++) { memset(bd[nb], 0, 12); memcpy(bd[nb], b10, 10); bt[nb++] = type; }
	spk_on(0);
	rf_dmr_tx_setup(tx_hz, power);
	tx_lc[6] = (uint8_t)(dmr_my_id >> 16); tx_lc[7] = (uint8_t)(dmr_my_id >> 8); tx_lc[8] = (uint8_t)dmr_my_id;
	want_ts_tx = want_ts ? want_ts : 1; tx_failed = 0; wake_try = 0; data_mode = 1; parity = 0;
	tx_state = T_DATA;
	uint32_t p = irq_off();
	if (!repeater) C7(0x400) = 0xC3;
	else if (!tc_locked()) { C7(0x400) = 0xC3; tx_state = T_WAKE1; }
	C7(0x408) = 0;
	txing = 1; txk_t = board_ticks(); txk_try = 0;
	irq_restore(p);
	return 1;
}
// #327: one token bucket shared by the automatic DMR answers: dmr_reply_poll() (private-call Proceed, radio check,
// call alert, confirmed-data ACK, Motorola text ACK) and the Call app's own check answer and busy reply.
// Burst of 6, then one more every 2.5 s. A refused answer is dropped, not delayed. Distress and emergency traffic
// does not use these paths, and nothing the user starts goes through here.
#define AUTO_REPLY_BURST 6u
#define AUTO_REPLY_REFILL_MS 2500u
static uint32_t ar_tokens_milli = AUTO_REPLY_BURST * 1000u;
static uint32_t ar_last;
static uint8_t ar_seen;
int dmr_auto_reply_allow(void)
{
	uint32_t now = board_ticks();
	if (!ar_seen) { ar_seen = 1; ar_last = now; }
	uint32_t dt = now - ar_last;
	uint32_t add = (uint32_t)(((uint64_t)dt * 1000u) / (AUTO_REPLY_REFILL_MS * TICK_MS));
	if (add) {
		ar_tokens_milli += add;
		if (ar_tokens_milli > AUTO_REPLY_BURST * 1000u) ar_tokens_milli = AUTO_REPLY_BURST * 1000u;
		ar_last += (uint32_t)(((uint64_t)add * AUTO_REPLY_REFILL_MS * TICK_MS) / 1000u);
	}
	if (ar_tokens_milli < 1000u) return 0;
	ar_tokens_milli -= 1000u;
	return 1;
}
int dmr_reply_poll(uint32_t tx_hz, int power, int allowed)
{
	if (farm_emcon_is_on()) { rp_type = 0; tms_to = 0; return 0; }
	uint32_t now = board_ticks();
	if (!rp_type && tms_to) {		// a Motorola text's acknowledgement: 00 03 BF 00 and its sequence number
		if (!allowed || now - tms_at > 5000u * TICK_MS) { tms_to = 0; return 0; }
		if (txing || now - last_burst_t < 70u * TICK_MS) return 0;
		if (!dmr_auto_reply_allow()) { tms_to = 0; return 0; }	// #327
		uint8_t a[6] = { 0x00, 0x03, 0xBF, 0x00, tms_seq, 0 }; int an = 5;
		if (tms_hi) { a[1] = 0x04; a[4] = (uint8_t)(0x80 | tms_seq); a[5] = (uint8_t)(tms_hi << 5); an = 6; }
		uint32_t to = tms_to; tms_to = 0;
		return send_udp_pre(tx_hz, power, to, 0, dmr_my_id, 4007, a, an, 16);
	}
	if (!rp_type) return 0;
	if (!allowed || now - rp_at > 2000u * TICK_MS) { rp_type = 0; return 0; }
	if (txing || now - last_burst_t < 70u * TICK_MS) return 0;
	if (!dmr_auto_reply_allow()) { rp_type = 0; return 0; }	// #327
	uint8_t b[10], t = rp_type;
	for (int i = 0; i < 10; i++) b[i] = rp_b[i];
	rp_type = 0;
	return send_reply(tx_hz, power, b, t, t == 0x30 ? 2 : 1);
}
// 1.5: a standard radio check (ETSI form: octet 3 = 0x80, 4-6 the radio checked, 7-9 us) or call alert (4-6 it, 7-9
// us) to dst, as Baofeng's own firmware and the other makes answer them; their answers come back as events Q / K
int dmr_send_check(uint32_t tx_hz, int power, uint32_t dst, int alert)
{
	if (!dmr_my_id) return 0;
	uint8_t b[10] = { (uint8_t)(0x80 | (alert ? 0x1F : 0x24)), 0x00, 0x00, (uint8_t)(alert ? 0x00 : 0x80),
		(uint8_t)(dst >> 16), (uint8_t)(dst >> 8), (uint8_t)dst, (uint8_t)(dmr_my_id >> 16), (uint8_t)(dmr_my_id >> 8), (uint8_t)dmr_my_id };
	return send_reply(tx_hz, power, b, 0x30, 2);
}
void dmr_set_my_id(uint32_t id) { dmr_my_id = id; }
// 1.5 (GitHub #75): Settings > DMR & digital > Text format. 0 Standard: UTF-16LE on UDP 5016, what Anytone, TYT and
// Baofeng's own firmware call "DMR standard" (KF7EEL's HBNet notes, from an AT-D878UV; ETSI TS 102 361-3 says big-
// endian, which is 1 ETSI, as WaveX 1.4 sent: a radio reading little-endian showed the sender with an empty message).
// 2 Motorola: TMS on UDP 4007. Every format is read whichever is set. WaveX's own ("#WX...") always go as 1.4 sent them
static int txt_fmt;
void dmr_text_format(int f) { txt_fmt = f; }
int dmr_send_sig(uint32_t tx_hz, int power, uint32_t dst, uint32_t src, char kind)	// a call signal (private, not logged)
{
	static const char h[] = "#WXC ";
	uint8_t b[12];
	for (int i = 0; i < 6; i++) { b[2 * i] = 0; b[2 * i + 1] = (uint8_t)(i < 5 ? h[i] : kind); }
	// 1.8 test6: a ring and the end of a call with the texts' long preamble (1 s), so a radio with dual watch or the
	// battery saver on is there by the time the signal itself comes; the answers go to a radio that waits for them
	return send_udp_pre(tx_hz, power, dst, 0, src, 5016, b, 12, kind == 'R' || kind == 'E' ? 16 : 4);
}
int dmr_send_text(uint32_t tx_hz, int power, uint32_t dst, int group, uint32_t src, const char *text)	// ETSI IP text
{
	uint8_t b[128]; int tl = 0;
	int f = text[0] == '#' && text[1] == 'W' && text[2] == 'X' ? 1 : txt_fmt;
	if (f == 2) {			// 1.5 (GitHub #75): Motorola's TMS (UDP 4007): length, header A0 (sequence follows,
		static uint8_t seq;	// no ACK asked), no address, the sequence number (5 bits, bit 7: one more octet:
		int n = 4;		// its 2 high bits and encoding 4), then UTF-16LE (RadioFoundry's dmr-data.md 5.1)
		b[2] = 0xA0; b[3] = 0x00; b[4] = (uint8_t)(0x80 | (seq & 0x1F)); b[5] = (uint8_t)(((seq >> 5) & 3) << 5 | 0x04);
		seq = (uint8_t)((seq + 1) & 0x7F);
		n = 6;
		b[n++] = 0x0D; b[n++] = 0; b[n++] = 0x0A; b[n++] = 0;	// 1.7 (GitHub #75): CR LF first, as MOTOTRBO and Baofeng's own M-SMS send it
		while (text[tl] && tl < 56) { b[n++] = (uint8_t)text[tl]; b[n++] = 0; tl++; }
		b[0] = (uint8_t)((n - 2) >> 8); b[1] = (uint8_t)(n - 2);
		if (!send_udp_pre(tx_hz, power, dst, group, src, 4007, b, n, 16)) return 0;
	} else {			// UTF-16 on UDP 5016: little-endian (Standard) or big-endian (ETSI)
		while (text[tl] && tl < 60) { b[2 * tl + (f == 1)] = (uint8_t)text[tl]; b[2 * tl + (f != 1)] = 0; tl++; }
		if (!send_udp_pre(tx_hz, power, dst, group, src, 5016, b, 2 * tl, text[0] == '#' && text[1] == 'W' ? 4 : 16)) return 0;
	}
	if (dmr_nmsg == DMR_NMSG) { memmove(&dmr_msgs[0], &dmr_msgs[1], sizeof dmr_msgs[0] * (DMR_NMSG - 1)); dmr_nmsg--; }
	dmr_msg_t *m = &dmr_msgs[dmr_nmsg++];
	m->src = src; m->dst = dst; m->group = (uint8_t)group; m->mine = 1; m->unread = 0; m->st = DMR_ST_SENDING; m->at = dmr_clock_min;
	strncpy(m->text, text, sizeof m->text - 1); m->text[sizeof m->text - 1] = 0;
	dmr_msg_seq++;
	return 1;
}
// APRS over DMR: a Motorola LRRP triggered location report (UDP 4001) to the gateway ID, private (RadioFoundry's
// dmrLrrp.c: request ID 00000001, position token 0x51 with a 10 m radius). lat / lon in 1e-5 degree
static int uvar(uint8_t *o, uint32_t v) { uint8_t t[5]; int n = 0; do { t[n++] = v & 0x7F; v >>= 7; } while (v); for (int i = 0; i < n; i++) o[i] = (uint8_t)(t[n - 1 - i] | (i < n - 1 ? 0x80 : 0)); return n; }
static int lrrp_encode_pos(uint8_t *tok, const uint8_t req_id[4], int32_t lat_e5, int32_t lon_e5)
{
	int n = 0;
	tok[n++] = 0x22; n += uvar(tok + n, 4);
	for (int i = 0; i < 4; i++) tok[n++] = req_id[i];
	uint64_t latN = (uint64_t)(lat_e5 < 0 ? -lat_e5 : lat_e5) * 6u, lonN = (uint64_t)(lon_e5 < 0 ? -lon_e5 : lon_e5) * 6u;	// 1/600000 degree
	uint64_t lm = ((latN << 25) + 421875u) / (2u * 421875u), om = ((lonN << 24) + 421875u) / (2u * 421875u);
	uint32_t latRaw = lm > 0x7FFFFFFFu ? 0x7FFFFFFFu : (uint32_t)lm;
	if (lat_e5 < 0 && latN) latRaw |= 0x80000000u;
	int32_t lonRaw = lon_e5 >= 0 ? (om > 0x7FFFFFFFu ? 0x7FFFFFFF : (int32_t)om) : (om > 0x80000000u ? (int32_t)0x80000000 : (int32_t)-(int64_t)om);
	tok[n++] = 0x51;
	for (int i = 3; i >= 0; i--) tok[n++] = (uint8_t)(latRaw >> (8 * i));
	for (int i = 3; i >= 0; i--) tok[n++] = (uint8_t)((uint32_t)lonRaw >> (8 * i));
	n += uvar(tok + n, 10); tok[n++] = 0;
	return n;
}
int dmr_send_position(uint32_t tx_hz, int power, uint32_t gateway, uint32_t src, int32_t lat_e5, int32_t lon_e5)
{
	static const uint8_t id1[4] = { 0, 0, 0, 1 };
	uint8_t tok[40]; int n = lrrp_encode_pos(tok, id1, lat_e5, lon_e5);
	uint8_t doc[48]; int m = uvar(doc, 0x0D); m += uvar(doc + m, (uint32_t)n);
	memcpy(doc + m, tok, (size_t)n); m += n;
	return send_udp(tx_hz, power, gateway, 0, src, 4001, doc, m);
}
// 1.8-homestead11: standard Motorola LRRP Immediate Location Request (PDU 0x05) on UDP 4001, 16-CSBK preamble for DW/saver wake
int dmr_send_gps_ping(uint32_t tx_hz, int power, uint32_t dst, uint32_t src)
{
	if (!dst || !src) return 0;
	uint8_t tok[12]; int n = 0;
	tok[n++] = 0x22; n += uvar(tok + n, 4);
	tok[n++] = 0x57; tok[n++] = 0x58; tok[n++] = 0x50; tok[n++] = ++gps_req_seq;	// "WXP" + seq
	tok[n++] = 0x52;				// LRRP request 2D point
	uint8_t doc[16]; int m = uvar(doc, 0x05); m += uvar(doc + m, (uint32_t)n);
	memcpy(doc + m, tok, (size_t)n); m += n;
	return send_udp_pre(tx_hz, power, dst, 0, src, 4001, doc, m, 16);
}
// 1.8-homestead11: auto-reply to an LRRP Immediate Location Request with PDU 0x07 (0x51 fix, or 0x37 0x06 no-fix)
// 1.8-homestead19d: base fixed position. With the option On and no live fix, a position answer carries the saved Home
// waypoint instead, flagged fixed (spare flag bit 0x08 of the position flags; homing reply: pay[1] bit 1). LRRP has no
// spare flag, so its answer carries Home unflagged.
int dmr_gps_reply_poll(uint32_t tx_hz, int power, int allowed, int has_fix, int32_t lat_e5, int32_t lon_e5)
{
	if (farm_emcon_is_on()) { gps_rep_to = 0; return 0; }
	if (!gps_rep_to) return 0;
	uint32_t now = board_ticks();
	if (!allowed || !dmr_my_id || now - gps_rep_at > 3000u * TICK_MS) { gps_rep_to = 0; return 0; }
	if (txing || dmr_call.active || now - last_burst_t < 120u * TICK_MS) return 0;
	if (!has_fix && farm_fixed_pos_apply(has_fix, &lat_e5, &lon_e5)) has_fix = 1;	// 1.8-homestead19d
	uint32_t to = gps_rep_to;
	uint8_t req[4]; memcpy(req, gps_rep_id, 4);
	gps_rep_to = 0;
	uint8_t tok[40]; int n = 0;
	if (has_fix) {
		n = lrrp_encode_pos(tok, req, lat_e5, lon_e5);
	} else {
		tok[n++] = 0x22; n += uvar(tok + n, 4);
		for (int i = 0; i < 4; i++) tok[n++] = req[i];
		tok[n++] = 0x37; tok[n++] = 0x06;	// LRRP Result Code: position unavailable (no GPS fix)
	}
	uint8_t doc[48]; int m = uvar(doc, 0x07); m += uvar(doc + m, (uint32_t)n);
	memcpy(doc + m, tok, (size_t)n); m += n;
	int ok = send_udp_pre(tx_hz, power, to, 0, dmr_my_id, 4001, doc, m, 16);
	if (ok) { gps_rep_last_t = now; gps_rep_sent = 1; }
	return ok;
}
// 1.8-homestead12: Find-Radio Beacon (WXB) & Silent Status Ping (WXS) on UDP 4002
int dmr_send_find_beacon(uint32_t tx_hz, int power, uint32_t dst, uint32_t src, uint8_t cmd)
{
	if (!dst || !src || cmd < 1 || cmd > 3) return 0;
	uint8_t pkt[6] = { 'W', 'X', 'B', cmd, ++farm_tx_seq, 0 };
	int pre = cmd == 1 ? 16 : cmd == 2 ? 8 : 4;
	int pwr = cmd == 3 ? 0 : power;	// RF beacon pulse is ALWAYS Low power
	return send_udp_pre(tx_hz, pwr, dst, 0, src, 4002, pkt, 6, pre);
}
int dmr_send_status_ping(uint32_t tx_hz, int power, uint32_t dst, uint32_t src, uint8_t code, int has_gps, int32_t lat_e5, int32_t lon_e5)
{
	if (!dst || !src || code < 1 || code > 3) return 0;
	int fixed = !has_gps && farm_fixed_pos_apply(has_gps, &lat_e5, &lon_e5);	if (fixed) has_gps = 1;	// 1.8-homestead19d
	uint8_t pkt[16];
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'S';
	pkt[3] = code; pkt[4] = ++farm_tx_seq; pkt[5] = (uint8_t)((has_gps ? 1 : 0) | 2 | (fixed ? FARM_POS_FIXED : 0) | (fixed ? 0 : gps_suspect_bit(has_gps)));
	int len = 6;
	if (has_gps) {
		uint32_t la = (uint32_t)lat_e5, lo = (uint32_t)lon_e5;
		pkt[6] = (uint8_t)(la >> 24); pkt[7] = (uint8_t)(la >> 16); pkt[8] = (uint8_t)(la >> 8); pkt[9] = (uint8_t)la;
		pkt[10] = (uint8_t)(lo >> 24); pkt[11] = (uint8_t)(lo >> 16); pkt[12] = (uint8_t)(lo >> 8); pkt[13] = (uint8_t)lo;
		len = 14;
	}
	pkt[len++] = farm_my_spd;
	pkt[len++] = farm_my_hdg;
	return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, len, 16);
}
int dmr_send_link_check(uint32_t tx_hz, int power, uint32_t dst, uint32_t src)
{
	if (enc_farm_ch() && farm_guard_is_on()) {
		uint8_t pkt[14], pay[3], mac[2];
		pay[0] = ++farm_tx_seq; pay[1] = 0; pay[2] = 0;
		uint32_t nonce = farm_next_nonce();
		uint8_t flags = 0;
		if (crypt_farm_seal(src, nonce, flags, pay, 3, mac)) flags |= 1u;
		pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'L'; pkt[3] = 0x11; pkt[4] = flags;
		pkt[5] = (uint8_t)(nonce >> 24); pkt[6] = (uint8_t)(nonce >> 16); pkt[7] = (uint8_t)(nonce >> 8); pkt[8] = (uint8_t)nonce;
		memcpy(pkt + 9, pay, 3); pkt[12] = mac[0]; pkt[13] = mac[1];
		return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, 14, 12);
	}
	uint8_t pkt[5] = { 'W', 'X', 'L', 1, ++farm_tx_seq };
	return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, 5, 12);
}
int dmr_send_homing_ping(uint32_t tx_hz, int power, uint32_t dst, uint32_t src)
{
	uint8_t pkt[14], pay[4], mac[2];
	pay[0] = ++farm_tx_seq; pay[1] = 1; pay[2] = 0; pay[3] = 0;
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 0;
	if (crypt_farm_seal(src, nonce, flags, pay, 4, mac)) flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'H'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16); pkt[6] = (uint8_t)(nonce >> 8); pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 4); pkt[12] = mac[0]; pkt[13] = mac[1];
	return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, 14, 12);
}
int dmr_send_echo_reply(uint32_t tx_hz, int power, uint32_t dst, uint32_t src, int8_t rx_rssi)
{
	if (!dst || !src) return 0;
	uint8_t pkt[6] = { 'W', 'X', 'L', 3, ++farm_tx_seq, (uint8_t)rx_rssi };
	return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, 6, 8);
}
int dmr_send_distress(uint32_t tx_hz, int power, uint32_t src, int is_ack, int has_gps, int32_t lat_e5, int32_t lon_e5)
{
	return dmr_send_distress_ex(tx_hz, power, src, is_ack, 0, has_gps, lat_e5, lon_e5);
}
int dmr_send_distress_ex(uint32_t tx_hz, int power, uint32_t src, int is_ack, int is_duress, int has_gps, int32_t lat_e5, int32_t lon_e5)
{
	if (!src) return 0;
	uint8_t pkt[22], pay[12], mac[2];
	memset(pay, 0, sizeof pay);
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = (uint8_t)((is_ack ? 2 : 0) | (is_duress ? 4 : 0));
	pay[0] = ++farm_tx_seq;
	pay[1] = (uint8_t)((has_gps ? 1u : 0u) | (is_ack ? 0 : gps_suspect_bit(has_gps)));
	uint32_t la = has_gps ? (uint32_t)lat_e5 : 0u, lo = has_gps ? (uint32_t)lon_e5 : 0u;
	pay[2] = (uint8_t)(la >> 24); pay[3] = (uint8_t)(la >> 16); pay[4] = (uint8_t)(la >> 8); pay[5] = (uint8_t)la;
	pay[6] = (uint8_t)(lo >> 24); pay[7] = (uint8_t)(lo >> 16); pay[8] = (uint8_t)(lo >> 8); pay[9] = (uint8_t)lo;
	pay[10] = farm_my_spd; pay[11] = farm_my_hdg;
	if (crypt_farm_seal(src, nonce, flags, pay, 12, mac)) flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'D'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16); pkt[6] = (uint8_t)(nonce >> 8); pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 12);
	pkt[20] = mac[0]; pkt[21] = mac[1];
	return send_udp_pre(tx_hz, is_ack ? power : 2, 0xFFFFFFu, 1, src, 4002, pkt, 22, 16);
}
int dmr_send_waypoint(uint32_t tx_hz, int power, uint32_t dst, uint32_t src, uint8_t slot, int32_t lat_e5, int32_t lon_e5)
{
	if (!dst || !src || slot >= 6) return 0;
	uint8_t pkt[20], pay[10], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 0;
	pay[0] = ++farm_tx_seq; pay[1] = slot;
	uint32_t la = (uint32_t)lat_e5, lo = (uint32_t)lon_e5;
	pay[2] = (uint8_t)(la >> 24); pay[3] = (uint8_t)(la >> 16); pay[4] = (uint8_t)(la >> 8); pay[5] = (uint8_t)la;
	pay[6] = (uint8_t)(lo >> 24); pay[7] = (uint8_t)(lo >> 16); pay[8] = (uint8_t)(lo >> 8); pay[9] = (uint8_t)lo;
	if (crypt_farm_seal(src, nonce, flags, pay, 10, mac)) flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'P'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16); pkt[6] = (uint8_t)(nonce >> 8); pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 10);
	pkt[18] = mac[0]; pkt[19] = mac[1];
	return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, 20, 16);
}
int dmr_channel_cc(void) { return cur_cc; }
int dmr_send_fleet_move(uint32_t tx_hz, int power, uint32_t src, uint8_t seq, uint8_t target_idx, int is_ack, uint32_t dst)
{
	if (!src || target_idx >= FARM_CH_N) return 0;
	uint8_t pkt[14], pay[4], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = (uint8_t)(is_ack ? 2 : 0);
	pay[0] = seq; pay[1] = target_idx; pay[2] = 0; pay[3] = 0;
	if (crypt_farm_seal(src, nonce, flags, pay, 4, mac)) flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'Q'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16); pkt[6] = (uint8_t)(nonce >> 8); pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 4);
	pkt[12] = mac[0]; pkt[13] = mac[1];
	return send_udp_pre(tx_hz, power, is_ack ? dst : 0xFFFFFFu, is_ack ? 0 : 1, src, 4002, pkt, 14, is_ack ? 8 : 12);
}
int dmr_send_speed_alert(uint32_t tx_hz, int power, uint32_t dst, uint32_t src, uint8_t spd_mph, int has_gps, int32_t lat_e5, int32_t lon_e5)
{
	if (!dst || !src) return 0;
	uint8_t pkt[23], pay[12], mac[2];
	memset(pay, 0, sizeof pay);
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 0;
	pay[0] = ++farm_tx_seq; pay[1] = spd_mph; pay[2] = (uint8_t)((has_gps ? 1 : 0) | gps_suspect_bit(has_gps)); pay[3] = farm_my_hdg;
	if (has_gps) {
		uint32_t la = (uint32_t)lat_e5, lo = (uint32_t)lon_e5;
		pay[4] = (uint8_t)(la >> 24); pay[5] = (uint8_t)(la >> 16); pay[6] = (uint8_t)(la >> 8); pay[7] = (uint8_t)la;
		pay[8] = (uint8_t)(lo >> 24); pay[9] = (uint8_t)(lo >> 16); pay[10] = (uint8_t)(lo >> 8); pay[11] = (uint8_t)lo;
	}
	if (crypt_farm_seal(src, nonce, flags, pay, 12, mac)) flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'S'; pkt[3] = 0x14; pkt[4] = flags;
	pkt[5] = (uint8_t)(nonce >> 24); pkt[6] = (uint8_t)(nonce >> 16); pkt[7] = (uint8_t)(nonce >> 8); pkt[8] = (uint8_t)nonce;
	memcpy(pkt + 9, pay, 12);
	pkt[21] = mac[0]; pkt[22] = mac[1];
	return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, 23, 12);
}
int dmr_send_range(uint32_t tx_hz, int power, uint32_t src, uint32_t dst, int is_group, uint8_t flags, uint8_t seq,
                   uint8_t dist_idx, uint8_t half_deg, uint16_t bearing_deg, int has_gps, int32_t lat_e5, int32_t lon_e5, uint16_t dist_m)
{
	if (!src || (!is_group && !dst)) return 0;
	uint8_t pkt[26], pay[16], mac[2];
	memset(pay, 0, sizeof pay);
	uint32_t nonce = farm_next_nonce();
	pay[0] = seq; pay[1] = dist_idx; pay[2] = half_deg; pay[3] = (uint8_t)((has_gps ? 1 : 0) | gps_suspect_bit(has_gps));
	pay[4] = (uint8_t)(bearing_deg >> 8); pay[5] = (uint8_t)bearing_deg;
	if (has_gps) {
		uint32_t la = (uint32_t)lat_e5, lo = (uint32_t)lon_e5;
		pay[6] = (uint8_t)(la >> 24); pay[7] = (uint8_t)(la >> 16); pay[8] = (uint8_t)(la >> 8); pay[9] = (uint8_t)la;
		pay[10] = (uint8_t)(lo >> 24); pay[11] = (uint8_t)(lo >> 16); pay[12] = (uint8_t)(lo >> 8); pay[13] = (uint8_t)lo;
	}
	pay[14] = (uint8_t)(dist_m >> 8); pay[15] = (uint8_t)dist_m;
	if (crypt_farm_seal(src, nonce, flags, pay, 16, mac)) flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'R'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16); pkt[6] = (uint8_t)(nonce >> 8); pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 16);
	pkt[24] = mac[0]; pkt[25] = mac[1];
	return send_udp_pre(tx_hz, power, is_group ? 0xFFFFFFu : dst, is_group ? 1 : 0, src, 4002, pkt, 26, is_group ? 16 : 8);
}

int dmr_send_mesh_relay_ex(uint32_t tx_hz, int power, uint32_t my_id, uint32_t orig_src, uint32_t orig_dst,
                           int is_group, uint32_t msg_id, uint8_t hops_left, uint32_t relay_id,
                           const uint8_t *inner, uint8_t inner_len)
{
	if (!my_id || !orig_src || !inner || !inner_len || inner_len > FARM_MESH_MAX_INNER) return 0;
	uint8_t pkt[19 + FARM_MESH_MAX_INNER];
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'M';
	pkt[3] = (uint8_t)((is_group ? 4u : 0u) | (relay_id ? 8u : 0u));
	pkt[4] = hops_left;
	pkt[5] = (uint8_t)(orig_src >> 16); pkt[6] = (uint8_t)(orig_src >> 8); pkt[7] = (uint8_t)orig_src;
	pkt[8] = (uint8_t)(orig_dst >> 16); pkt[9] = (uint8_t)(orig_dst >> 8); pkt[10] = (uint8_t)orig_dst;
	pkt[11] = (uint8_t)(msg_id >> 24); pkt[12] = (uint8_t)(msg_id >> 16);
	pkt[13] = (uint8_t)(msg_id >> 8);  pkt[14] = (uint8_t)msg_id;
	pkt[15] = inner_len;
	memcpy(pkt + 16, inner, inner_len);
	int total = 16 + inner_len;
	if (relay_id) {
		pkt[total++] = (uint8_t)(relay_id >> 16);
		pkt[total++] = (uint8_t)(relay_id >> 8);
		pkt[total++] = (uint8_t)relay_id;
	}
	return send_udp_pre(tx_hz, power, 0xFFFFFFu, 1, my_id, 4002, pkt, total, 8);
}

int dmr_send_mesh_relay(uint32_t tx_hz, int power, uint32_t my_id, uint32_t orig_src, uint32_t orig_dst,
                        int is_group, uint32_t msg_id, uint8_t hops_left, const uint8_t *inner, uint8_t inner_len)
{
	return dmr_send_mesh_relay_ex(tx_hz, power, my_id, orig_src, orig_dst, is_group, msg_id, hops_left, 0, inner, inner_len);
}

int dmr_send_mesh_receipt_ex(uint32_t tx_hz, int power, uint32_t my_id, uint32_t dst, uint32_t msg_id,
                             uint8_t hops, uint8_t via_slot)
{
	if (!my_id || !dst) return 0;
	uint8_t pkt[18], pay[8], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 2u;
	pay[0] = (uint8_t)(msg_id >> 24); pay[1] = (uint8_t)(msg_id >> 16);
	pay[2] = (uint8_t)(msg_id >> 8);  pay[3] = (uint8_t)msg_id;
	pay[4] = (uint8_t)(dst >> 16); pay[5] = (uint8_t)(dst >> 8); pay[6] = (uint8_t)dst;
	pay[7] = (uint8_t)((hops & 0x0Fu) | ((via_slot & 0x0Fu) << 4));
	if (crypt_farm_seal(my_id, nonce, flags, pay, 8, mac)) flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'M'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 8);
	pkt[16] = mac[0]; pkt[17] = mac[1];
	return send_udp_pre(tx_hz, power, 0xFFFFFFu, 1, my_id, 4002, pkt, 18, 6);
}

int dmr_send_mesh_receipt(uint32_t tx_hz, int power, uint32_t my_id, uint32_t dst, uint32_t msg_id, uint8_t hops)
{
	return dmr_send_mesh_receipt_ex(tx_hz, power, my_id, dst, msg_id, hops, 0);
}

int dmr_send_nbr_beacon(uint32_t tx_hz, int power, uint32_t src, uint8_t batt_pct, int is_parked,
                        const int8_t peer_rssi[5])
{
	if (!src) return 0;
	uint8_t pkt[18], pay[8], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 0;
	pay[0] = batt_pct;
	pay[1] = (uint8_t)(is_parked & 3u);	// 0=none, 1=Parked, 2=Base
	for (int i = 0; i < 5; i++) pay[2 + i] = peer_rssi ? (uint8_t)peer_rssi[i] : 0u;
	pay[7] = 0;
	if (!crypt_farm_seal(src, nonce, flags, pay, 8, mac)) return 0;
	flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'N'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 8);
	pkt[16] = mac[0]; pkt[17] = mac[1];
	return send_udp_pre(tx_hz, power, 0xFFFFFFu, 1, src, 4002, pkt, 18, 6);
}

int dmr_send_rally(uint32_t tx_hz, int power, uint32_t src, uint32_t dst, int is_group, uint8_t sub,
                   uint8_t seq, uint8_t wp_idx, uint8_t countdown_min, int32_t lat_e5, int32_t lon_e5)
{
	if (!src) return 0;
	uint8_t pkt[22], pay[12], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = (uint8_t)((sub >= 2 && sub <= 4) ? 2u : 0u);
	pay[0] = sub; pay[1] = seq; pay[2] = wp_idx; pay[3] = countdown_min;
	pay[4] = (uint8_t)((uint32_t)lat_e5 >> 24); pay[5] = (uint8_t)((uint32_t)lat_e5 >> 16);
	pay[6] = (uint8_t)((uint32_t)lat_e5 >> 8);  pay[7] = (uint8_t)lat_e5;
	pay[8] = (uint8_t)((uint32_t)lon_e5 >> 24); pay[9] = (uint8_t)((uint32_t)lon_e5 >> 16);
	pay[10] = (uint8_t)((uint32_t)lon_e5 >> 8); pay[11] = (uint8_t)lon_e5;
	if (!crypt_farm_seal(src, nonce, flags, pay, 12, mac)) return 0;
	flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'V'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 12);
	pkt[20] = mac[0]; pkt[21] = mac[1];
	if (!is_group && dst && sub == 1) farm_rel_start(dst, nonce, 0, pkt, 22, board_ticks() / TICK_MS);
	return send_udp_pre(tx_hz, power, is_group ? 0xFFFFFFu : dst, is_group ? 1 : 0, src, 4002, pkt, 22, (sub >= 2 && sub <= 4) ? 6 : 10);
}

int dmr_send_sec_cmd(uint32_t tx_hz, int power, uint32_t src, uint32_t target_id, int is_group,
                     uint8_t action, uint32_t ctr, const uint8_t mac4[4])
{
	if (!src || !mac4) return 0;
	uint8_t pkt[22], pay[12], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = (uint8_t)(action == FARM_SEC_ACT_ACK ? 2u : 0u);
	pay[0] = action;
	pay[1] = (uint8_t)(target_id >> 16); pay[2] = (uint8_t)(target_id >> 8); pay[3] = (uint8_t)target_id;
	pay[4] = (uint8_t)(ctr >> 24); pay[5] = (uint8_t)(ctr >> 16);
	pay[6] = (uint8_t)(ctr >> 8);  pay[7] = (uint8_t)ctr;
	memcpy(pay + 8, mac4, 4);
	if (!crypt_farm_seal(src, nonce, flags, pay, 12, mac)) return 0;
	flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'Z'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 12);
	pkt[20] = mac[0]; pkt[21] = mac[1];
	uint32_t dst = is_group ? 0xFFFFFFu : target_id;
	if (!is_group && dst && action != FARM_SEC_ACT_ACK) farm_rel_start(dst, nonce, 0, pkt, 22, board_ticks() / TICK_MS);
	return send_udp_pre(tx_hz, power, dst, is_group ? 1 : 0, src, 4002, pkt, 22, action == FARM_SEC_ACT_ACK ? 6 : 12);
}

int dmr_send_wx_alert(uint32_t tx_hz, int power, uint32_t src, uint8_t seq, uint8_t noaa_idx)
{
	if (!src) return 0;
	uint8_t pkt[14], pay[4], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 0;
	pay[0] = seq; pay[1] = noaa_idx; pay[2] = 0; pay[3] = 0;
	if (!crypt_farm_seal(src, nonce, flags, pay, 4, mac)) return 0;
	flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'E'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 4);
	pkt[12] = mac[0]; pkt[13] = mac[1];
	return send_udp_pre(tx_hz, power, 0xFFFFFFu, 1, src, 4002, pkt, 14, 10);
}

int dmr_take_sec_wipe_due(void)
{
	if (!dmr_sec_wipe_due) return 0;
	dmr_sec_wipe_due = 0;
	return 1;
}

int dmr_send_godark(uint32_t tx_hz, int power, uint32_t src, uint8_t seq, int go_light, int silent, int is_ack, uint32_t dst)
{
	if (!src) return 0;
	uint8_t pkt[14], pay[4], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = (uint8_t)((is_ack ? 2u : 0u) | (go_light ? 4u : 0u) | (silent ? 8u : 0u));
	pay[0] = seq; pay[1] = (uint8_t)(go_light ? 1u : 0u); pay[2] = 0; pay[3] = 0;
	if (crypt_farm_seal(src, nonce, flags, pay, 4, mac)) flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'G'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 4);
	pkt[12] = mac[0]; pkt[13] = mac[1];
	return send_udp_pre(tx_hz, power, is_ack ? dst : 0xFFFFFFu, is_ack ? 0 : 1, src, 4002, pkt, 14, is_ack ? 6 : 12);
}

int dmr_send_rekey_offer(uint32_t tx_hz, int power, uint32_t src, uint32_t dst, uint8_t sess, uint8_t slot, uint8_t kid,
                         const uint8_t kcv[3], const uint8_t key[32])
{
	if (!src || !dst || !kcv || !key) return 0;
	uint8_t pkt[49], pay[39], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 0;
	pay[0] = 1u; pay[1] = sess; pay[2] = slot; pay[3] = kid;
	memcpy(pay + 4, kcv, 3);
	memcpy(pay + 7, key, 32);
	if (!crypt_farm_seal(src, nonce, flags, pay, 39, mac)) return 0;
	flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'K'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 39);
	pkt[47] = mac[0]; pkt[48] = mac[1];
	farm_mesh_track_sent(dst, nonce);
	return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, 49, 12);
}

int dmr_send_rekey_ack(uint32_t tx_hz, int power, uint32_t src, uint32_t dst, uint8_t sess, uint8_t slot, uint8_t kid, const uint8_t kcv[2])
{
	if (!src || !dst || !kcv) return 0;
	uint8_t pkt[16], pay[6], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 2u;
	pay[0] = 2u; pay[1] = sess; pay[2] = slot; pay[3] = kid; pay[4] = kcv[0]; pay[5] = kcv[1];
	if (!crypt_farm_seal(src, nonce, flags, pay, 6, mac)) return 0;
	flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'K'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 6);
	pkt[14] = mac[0]; pkt[15] = mac[1];
	return send_udp_pre(tx_hz, power, dst, 0, src, 4002, pkt, 16, 8);
}

int dmr_send_rekey_commit(uint32_t tx_hz, int power, uint32_t src, uint8_t sess, uint8_t slot, uint8_t kid, uint8_t delay_s, const uint8_t kcv[3])
{
	if (!src || !kcv) return 0;
	uint8_t pkt[18], pay[8], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 0;
	pay[0] = 3u; pay[1] = sess; pay[2] = slot; pay[3] = kid; pay[4] = delay_s;
	memcpy(pay + 5, kcv, 3);
	if (!crypt_farm_seal(src, nonce, flags, pay, 8, mac)) return 0;
	flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'K'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 8);
	pkt[16] = mac[0]; pkt[17] = mac[1];
	return send_udp_pre(tx_hz, power, 0xFFFFFFu, 1, src, 4002, pkt, 18, 12);
}

int dmr_send_rekey_abort(uint32_t tx_hz, int power, uint32_t src, uint8_t sess)
{
	if (!src) return 0;
	uint8_t pkt[12], pay[2], mac[2];
	uint32_t nonce = farm_next_nonce();
	uint8_t flags = 0;
	pay[0] = 4u; pay[1] = sess;
	if (!crypt_farm_seal(src, nonce, flags, pay, 2, mac)) return 0;
	flags |= 1u;
	pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'K'; pkt[3] = flags;
	pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16);
	pkt[6] = (uint8_t)(nonce >> 8);  pkt[7] = (uint8_t)nonce;
	memcpy(pkt + 8, pay, 2);
	pkt[10] = mac[0]; pkt[11] = mac[1];
	return send_udp_pre(tx_hz, power, 0xFFFFFFu, 1, src, 4002, pkt, 12, 10);
}

int dmr_tx_vrelay_start(uint32_t tx_hz, int power, uint32_t dst, int group, uint32_t src)
{
	if (!active || txing || rf.section == '-' || !tx_policy_ok(tx_hz, 1)) return 0;
	spk_on(0);
	rf_dmr_tx_setup(tx_hz, power);
	tx_lc[0] = group ? 0x00 : 0x03; tx_lc[1] = 0;
	tx_lc[2] = 0x08;	// 1.8-homestead18: Voice Relay loop-prevention marker bit in LC service options
	if (crypt_tx_on()) { tx_lc[1] = 0x10; tx_lc[2] |= 0x40; }
	tx_pi = crypt_tx_on() && crypt_tx_begin(board_ticks() ^ src << 8, tx_pihdr, dst); tx_sf = 0;
	tas_build();
	ambe_decode(silence, silence_bits);
	tx_lc[3] = (uint8_t)(dst >> 16); tx_lc[4] = (uint8_t)(dst >> 8); tx_lc[5] = (uint8_t)dst;
	tx_lc[6] = (uint8_t)(src >> 16); tx_lc[7] = (uint8_t)(src >> 8); tx_lc[8] = (uint8_t)src;
	tq_head = tq_tail = 0; mic_head = mic_tail = 0;
	tx_state = T_HDR1; tx_n = 0; parity = 0; tx_want_end = 0;
	want_ts_tx = want_ts ? want_ts : 1; tx_failed = 0; wake_try = 0; data_mode = 0;
	vrelay_txing = 1;
	uint32_t p = irq_off();
	C7(0x400) = 0xC3;
	C7(0x408) = 0;
	txing = 1; txk_t = board_ticks(); txk_try = 0;
	irq_restore(p);
	return 1;
}

int dmr_farm_reply_poll(uint32_t tx_hz, int power, int allowed, int has_gps, int32_t lat_e5, int32_t lon_e5)
{
	int pos_fixed = !has_gps && farm_fixed_pos_apply(has_gps, &lat_e5, &lon_e5);	if (pos_fixed) has_gps = 1;	// 1.8-homestead19d
	if (!allowed || !active || txing || dmr_call.active || !dmr_my_id) return 0;
	uint32_t now0 = board_ticks();
	if (gd_ack_to && now0 - gd_ack_at >= 220u * TICK_MS) {
		uint32_t to = gd_ack_to; uint8_t seq = gd_ack_seq, gl = gd_ack_light;
		gd_ack_to = 0;
		int ok = dmr_send_godark(tx_hz, power, dmr_my_id, seq, gl, 0, 1, to);
		if (ok) { gd_ack_last_t = now0; gd_ack_sent = 1; }
		if (!gl) farm_godark_after_ack_tx();
		return ok;
	}
	if (!farm_emcon_is_on() && rk_ack_to && now0 - rk_ack_at >= 240u * TICK_MS) {
		uint32_t to = rk_ack_to; uint8_t ss = rk_ack_sess, sl = rk_ack_slot, kd = rk_ack_kid;
		uint8_t k2[2] = { rk_ack_kcv[0], rk_ack_kcv[1] };
		rk_ack_to = 0;
		return dmr_send_rekey_ack(tx_hz, power, dmr_my_id, to, ss, sl, kd, k2);
	}
	if (!farm_emcon_is_on() && sec_ack_to && now0 - sec_ack_at >= 200u * TICK_MS) {
		uint32_t to = sec_ack_to, ctr = sec_ack_ctr; uint8_t act = sec_ack_act, do_w = sec_ack_wipe;
		uint8_t z4[4] = { act, 0, 0, 0 };
		sec_ack_to = 0; sec_ack_wipe = 0;
		int ok = dmr_send_sec_cmd(tx_hz, power, dmr_my_id, to, 0, FARM_SEC_ACT_ACK, ctr, z4);
		if (do_w) dmr_sec_wipe_due = 1;
		return ok;
	}
	if (!farm_emcon_is_on() && rally_ack_to && now0 - rally_ack_at >= 230u * TICK_MS) {
		uint32_t to = rally_ack_to; uint8_t sq = rally_ack_seq;
		rally_ack_to = 0;
		return dmr_send_rally(tx_hz, power, dmr_my_id, to, 0, 2u, sq, 0, 0, 0, 0);
	}
	if (!farm_emcon_is_on() && mesh_rcpt_to && now0 - mesh_rcpt_at >= 320u * TICK_MS) {
		uint32_t to = mesh_rcpt_to, mid = mesh_rcpt_id; uint8_t vs = mesh_rcpt_via;
		mesh_rcpt_to = 0; mesh_rcpt_via = 0;
		return dmr_send_mesh_receipt_ex(tx_hz, power, dmr_my_id, to, mid, farm_mesh_get_hops(), vs);
	}
	uint32_t now = board_ticks();
	if (farm_emcon_is_on()) { stat_ack_to = 0; link_ack_to = 0; wp_ack_to = 0; hom_ack_to = 0; move_ack_to = 0; return 0; }
	if (move_ack_to && (!allowed || !dmr_my_id || now - move_ack_at > 3000u * TICK_MS)) move_ack_to = 0;
	if (stat_ack_to && (!allowed || !dmr_my_id || now - stat_ack_at > 3000u * TICK_MS)) stat_ack_to = 0;
	if (move_ack_to && now - move_ack_at >= 180u * TICK_MS) {
		uint32_t to = move_ack_to; uint8_t seq = move_ack_seq, tgt = move_ack_tgt;
		move_ack_to = 0;
		int ok = dmr_send_fleet_move(tx_hz, power, dmr_my_id, seq, tgt, 1, to);
		if (ok) { move_ack_last_t = now; move_ack_sent = 1; }
		return ok;
	}
	if (link_ack_to && (!allowed || !dmr_my_id || now - link_ack_at > 3000u * TICK_MS)) link_ack_to = 0;
	if (wp_ack_to   && (!allowed || !dmr_my_id || now - wp_ack_at   > 3000u * TICK_MS)) wp_ack_to = 0;
	if (hom_ack_to  && (!allowed || !dmr_my_id || now - hom_ack_at  > 3000u * TICK_MS)) hom_ack_to = 0;
	if (!stat_ack_to && !link_ack_to && !wp_ack_to && !hom_ack_to && !move_ack_to) return 0;
	if (txing || dmr_call.active || now - last_burst_t < 120u * TICK_MS) return 0;
	if (link_ack_to) {
		uint32_t to = link_ack_to; uint8_t seq = link_ack_seq, auth = link_ack_auth; int8_t rssi = link_ack_rssi;
		link_ack_to = 0;
		int ok;
		if (auth) {
			uint8_t pkt[25], pay[14], mac[2];
			memset(pay, 0, sizeof pay);
			pay[0] = seq; pay[1] = (uint8_t)rssi;
			pay[2] = (uint8_t)((has_gps ? 1 : 0) | 2 | (farm_my_batt != 0xFF ? 4 : 0) | (pos_fixed ? FARM_POS_FIXED : 0) | (pos_fixed ? 0 : gps_suspect_bit(has_gps)));
			if (has_gps) {
				uint32_t la = (uint32_t)lat_e5, lo = (uint32_t)lon_e5;
				pay[3] = (uint8_t)(la >> 24); pay[4] = (uint8_t)(la >> 16); pay[5] = (uint8_t)(la >> 8); pay[6] = (uint8_t)la;
				pay[7] = (uint8_t)(lo >> 24); pay[8] = (uint8_t)(lo >> 16); pay[9] = (uint8_t)(lo >> 8); pay[10] = (uint8_t)lo;
			}
			pay[11] = farm_my_spd; pay[12] = farm_my_hdg; pay[13] = farm_my_batt;
			uint32_t nonce = farm_next_nonce();
			uint8_t flags = 0;
			if (crypt_farm_seal(dmr_my_id, nonce, flags, pay, 14, mac)) flags |= 1u;
			pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'L'; pkt[3] = 0x12; pkt[4] = flags;
			pkt[5] = (uint8_t)(nonce >> 24); pkt[6] = (uint8_t)(nonce >> 16); pkt[7] = (uint8_t)(nonce >> 8); pkt[8] = (uint8_t)nonce;
			memcpy(pkt + 9, pay, 14); pkt[23] = mac[0]; pkt[24] = mac[1];
			ok = send_udp_pre(tx_hz, power, to, 0, dmr_my_id, 4002, pkt, 25, 8);
		} else {
			uint8_t pkt[18];
			pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'L';
			pkt[3] = 2; pkt[4] = seq; pkt[5] = (uint8_t)rssi;
			pkt[6] = (uint8_t)((has_gps ? 1 : 0) | 2 | (farm_my_batt != 0xFF ? 4 : 0) | (pos_fixed ? FARM_POS_FIXED : 0) | (pos_fixed ? 0 : gps_suspect_bit(has_gps)));
			int len = 7;
			if (has_gps) {
				uint32_t la = (uint32_t)lat_e5, lo = (uint32_t)lon_e5;
				pkt[7] = (uint8_t)(la >> 24); pkt[8] = (uint8_t)(la >> 16); pkt[9] = (uint8_t)(la >> 8); pkt[10] = (uint8_t)la;
				pkt[11] = (uint8_t)(lo >> 24); pkt[12] = (uint8_t)(lo >> 16); pkt[13] = (uint8_t)(lo >> 8); pkt[14] = (uint8_t)lo;
				len = 15;
			}
			pkt[len++] = farm_my_spd;
			pkt[len++] = farm_my_hdg;
			if (farm_my_batt != 0xFF) pkt[len++] = farm_my_batt;
			ok = send_udp_pre(tx_hz, power, to, 0, dmr_my_id, 4002, pkt, len, 8);
		}
		if (ok) { link_ack_last_t = now; link_ack_sent = 1; }
		return ok;
	}
	if (hom_ack_to) {
		uint32_t to = hom_ack_to; uint8_t seq = hom_ack_seq;
		hom_ack_to = 0;
		uint8_t pkt[22], pay[12], mac[2];
		memset(pay, 0, sizeof pay);
		pay[0] = seq; pay[1] = (uint8_t)((has_gps ? 1 : 0) | (pos_fixed ? 2 : 0) | (pos_fixed ? 0 : gps_suspect_bit(has_gps)));	// 1.8-homestead19d: bit 1 = fixed position
		if (has_gps) {
			uint32_t la = (uint32_t)lat_e5, lo = (uint32_t)lon_e5;
			pay[2] = (uint8_t)(la >> 24); pay[3] = (uint8_t)(la >> 16); pay[4] = (uint8_t)(la >> 8); pay[5] = (uint8_t)la;
			pay[6] = (uint8_t)(lo >> 24); pay[7] = (uint8_t)(lo >> 16); pay[8] = (uint8_t)(lo >> 8); pay[9] = (uint8_t)lo;
		}
		pay[10] = farm_my_spd; pay[11] = farm_my_hdg;
		uint32_t nonce = farm_next_nonce();
		uint8_t flags = 2;
		if (crypt_farm_seal(dmr_my_id, nonce, flags, pay, 12, mac)) flags |= 1u;
		pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'H'; pkt[3] = flags;
		pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16); pkt[6] = (uint8_t)(nonce >> 8); pkt[7] = (uint8_t)nonce;
		memcpy(pkt + 8, pay, 12); pkt[20] = mac[0]; pkt[21] = mac[1];
		int ok = send_udp_pre(tx_hz, power, to, 0, dmr_my_id, 4002, pkt, 22, 8);
		if (ok) { hom_ack_last_t = now; hom_ack_sent = 1; }
		return ok;
	}
	if (stat_ack_to) {
		uint32_t to = stat_ack_to; uint8_t code = stat_ack_code, seq = stat_ack_seq;
		stat_ack_to = 0;
		uint8_t pkt[16];
		pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'S';
		pkt[3] = code; pkt[4] = seq; pkt[5] = (uint8_t)((has_gps ? 1 : 0) | 2 | (pos_fixed ? FARM_POS_FIXED : 0) | (pos_fixed ? 0 : gps_suspect_bit(has_gps)));
		int len = 6;
		if (has_gps) {
			uint32_t la = (uint32_t)lat_e5, lo = (uint32_t)lon_e5;
			pkt[6] = (uint8_t)(la >> 24); pkt[7] = (uint8_t)(la >> 16); pkt[8] = (uint8_t)(la >> 8); pkt[9] = (uint8_t)la;
			pkt[10] = (uint8_t)(lo >> 24); pkt[11] = (uint8_t)(lo >> 16); pkt[12] = (uint8_t)(lo >> 8); pkt[13] = (uint8_t)lo;
			len = 14;
		}
		pkt[len++] = farm_my_spd;
		pkt[len++] = farm_my_hdg;
		int ok = send_udp_pre(tx_hz, power, to, 0, dmr_my_id, 4002, pkt, len, 8);
		if (ok) { stat_ack_last_t = now; stat_ack_sent = 1; }
		return ok;
	}
	{
		uint32_t to = wp_ack_to; uint8_t slot = wp_ack_slot, seq = wp_ack_seq;
		wp_ack_to = 0;
		uint8_t pkt[20], pay[10], mac[2];
		memset(pay, 0, sizeof pay);
		pay[0] = seq; pay[1] = slot;
		uint32_t nonce = farm_next_nonce();
		uint8_t flags = 2;
		if (crypt_farm_seal(dmr_my_id, nonce, flags, pay, 10, mac)) flags |= 1u;
		pkt[0] = 'W'; pkt[1] = 'X'; pkt[2] = 'P'; pkt[3] = flags;
		pkt[4] = (uint8_t)(nonce >> 24); pkt[5] = (uint8_t)(nonce >> 16); pkt[6] = (uint8_t)(nonce >> 8); pkt[7] = (uint8_t)nonce;
		memcpy(pkt + 8, pay, 10);
		pkt[18] = mac[0]; pkt[19] = mac[1];
		int ok = send_udp_pre(tx_hz, power, to, 0, dmr_my_id, 4002, pkt, 20, 8);
		if (ok) { wp_ack_last_t = now; wp_ack_sent = 1; }
		return ok;
	}
}
void (*dmr_raw_rx)(int kind, const volatile uint8_t *d, int crc_ok, int slot);
int dmr_raw_space(void) { return RQ - (int)(rq_h - rq_t); }
int dmr_raw_push(int type, const uint8_t *d, int len)	// type: data type 0-10, or 0x80 | voice index (27 bytes)
{
	if (!active || dmr_raw_space() <= 0 || len > 27) return 0;
	int i = rq_h % RQ;
	rq[i].type = (uint8_t)type; rq[i].len = (uint8_t)len;
	for (int k = 0; k < len; k++) rq[i].d[k] = d[k];
	WX_SYNC(); rq_h++;
	return 1;
}
int dmr_raw_begin(uint32_t tx_hz, int power)	// key up for the queued bursts; raw_end at the queue's end
{
	if (!active) return 0;
	raw_end = 0;
	if (txing) return tx_state == T_RAW;
	if (rf.section == '-') return 0;
	if (!tx_policy_ok(tx_hz, 1)) return 0;
	spk_on(0);
	rf_dmr_tx_setup(tx_hz, power);
	tx_state = T_RAW; parity = 0; raw_voice = 0; raw_vi = 5; tx_failed = 0;
	uint32_t p = irq_off();
	C7(0x400) = 0xC3; C7(0x408) = 0;
	txing = 1; txk_t = board_ticks(); txk_try = 3;	// (the hotspot's bursts: a stall ends it, the host keys again)
	irq_restore(p);
	return 1;
}
void dmr_raw_end(int now)			// after what's queued (or now: dropped)
{
	if (now) { rq_t = rq_h; raw_voice = 0; }
	raw_end = 1;
}
int dmr_tx_failed(void) { return tx_failed; }
void dmr_tx_cleanup(void)			// a transmission that ended by itself (no repeater): back to receive
{
	C7(0x080) &= ~(1u << 4);
	if (keyed) { key_off(); keyed = 0; }
	rf_dmr_b_reset();
	uint32_t p = irq_off(); rx_after_tx(); irq_restore(p);
}

// ---- the main loop's share: codec work and the receiver's housekeeping ----
// 1.3 test5, as RadioFoundry's poll: a system request pending for 50 ms with no handler run in between. Its interrupt was
// lost and, its line staying high, no later one would come: nothing received until the radio left DMR. Dropped, so
// the next one rises. Counted from the first poll that saw it pending, and only the causes that were pending then
// are dropped: one that came this instant (its handler held off by this check) is left to its handler
static void sys_stuck_check(void)
{
	uint32_t p = irq_off();
	uint32_t pend = C7(0x398) & C7(0x39C), now = board_ticks();
	if (!pend || dmr_diag.sys_ints != sys_seen) { sys_seen = dmr_diag.sys_ints; sys_waiting = 0; }
	else if (!sys_waiting) { sys_waiting = 1; sys_wait_t = now; sys_pend = pend; }
	else if (now - sys_wait_t > 50u * TICK_MS) {
		uint32_t lost = sys_pend & pend;
		if (lost) { dmr_diag.stuck++; C7(0x3A0) = lost; }
		sys_waiting = 0;
	}
	irq_restore(p);
}
// 1.3 test5: sending, and no slot tick for 200 ms (RadioFoundry's stall check): the modem's slot clock isn't running, or
// its interrupt request was lost. 1.3's first tests had a check like this at the end of dmr_poll, after the line that
// leaves it while sending: it never ran, and a key-up without slot ticks sent nothing for as long as PTT was held.
// Every pending request dropped and the receiver's full restart; the transmission then keys up again where it was
// (three times at most, then it ends). Direct mode only, where our own slot clock never pauses: through a repeater the
// ticks come from its signal, and the wait for it to wake can have none for longer than this (left as it was)
static void tx_watch(void)
{
	uint32_t p = irq_off();
	uint32_t now = board_ticks(), quiet = now - t_tick;
	if (now - txk_t < quiet) quiet = now - txk_t;	// since the last slot tick, or the key-up if that was later
	// Through a repeater the wake-up wait follows the repeater's slot clock (0xC4): a repeater that never answers
	// gives no slot ticks, so tx_tick's 600 ms count never ran out and the radio stayed in TX with no error.
	// Count it here by time instead: 700 ms without a tick in the wait is one wake-up not answered (three, then fail)
	if (txing && repeater && (tx_state == T_WAKE1 || tx_state == T_WAKE2 || tx_state == T_WAKEWAIT) && quiet > 700u * TICK_MS) {
		if (keyed) { key_off(); keyed = 0; }
		if (++wake_try >= 3) { tx_state = T_DONE; tx_failed = 1; C7(0x408) = 0; txing = 0; rx_restart(); }
		else { txk_t = now; C7(0x400) = 0xC3; C7(0x408) = 0; tx_state = T_WAKE1; }	// active timing: ticks again
		irq_restore(p);
		return;
	}
	// Admitted, then the repeater went away (or its timing was never really there): through a repeater the slots follow
	// its signal, and with none nothing goes out while the screen said TX. 1.5 s without a slot ends the over
	if (txing && repeater && tx_state != T_DONE && quiet > 1500u * TICK_MS) {
		if (keyed) { key_off(); keyed = 0; }
		tx_state = T_DONE; tx_failed = 2; C7(0x408) = 0; txing = 0; rx_restart();
		irq_restore(p);
		return;
	}
	if (txing && !repeater && quiet > 200u * TICK_MS) {
		dmr_diag.stalls++;
		if (keyed) { key_off(); keyed = 0; }
		rx_restart();
		if (txk_try < 3 && tx_state != T_DONE) {
			txk_try++; txk_t = now; parity = 0;
			C7(0x400) = 0xC3; C7(0x408) = 0;	// active timing again: we set the slot clock
		} else { tx_state = T_DONE; txing = 0; }	// (radio.c then puts the receiver back: dmr_tx_cleanup)
	}
	irq_restore(p);
}
// 1.3 test6: the watch over the newer RF section's receive set-up (the comment at dmr_bset). Every 20 ms, not while
// sending. The level is read with the interrupts off: a burst's end (timer 5) may write to the RF chip too
static void b_watch(void)
{
	uint32_t now = board_ticks();
	if (rf.section != 'B' || now - b_t < 20u * TICK_MS) return;
	uint32_t dt = (now - b_t) / TICK_MS; b_t = now;
	if (dt > 100) dt = 100;
	uint32_t p = irq_off();
	int lvl = rf_dmr_level();
	uint32_t use = dmr_diag.usable, got = use - b_use0;
	b_use0 = use;
	irq_restore(p);
	dmr_diag.lvl = (int16_t)lvl;
	if (lvl >= B_SIG_DBM) b_quiet_ms = 0; else if (b_quiet_ms < 60000) b_quiet_ms = (uint16_t)(b_quiet_ms + dt);
	if (got) { b_nosync_ms = 0; if (b_good < 1000) b_good = (uint16_t)(b_good + got); }
	else if (b_quiet_ms <= 200) { if (b_nosync_ms < 60000) b_nosync_ms = (uint16_t)(b_nosync_ms + dt); }	// a signal, and nothing from it
	else b_nosync_ms = 0;
	int to = 0;
	if (b_quiet_ms >= 2000) { b_good = 0; if (!dmr_bset && b_cur != 1) to = 1; }	// quiet: the next signal starts on the stock set-up
	if (b_nosync_ms >= 800) {
		b_nosync_ms = 0; b_good = 0; dmr_diag.nosync++;
		// 1.3: counted only. The search through the set-ups (test6) is off: set-up 1, the stock firmware's, worked on
		// every newer radio tried, and the level it went by doesn't read right in the DMR set-up on that section
	}
	if (to && to != b_cur) {
		p = irq_off();
		if (b_quiet_ms < 2000) dmr_diag.moves++;
		b_apply(to); rx_restart();
		irq_restore(p);
	}
}
// PR #294: damaged and missing voice frames, as the other digital modes have it (conceal.h): the last good frame again,
// up to three in a row, then silence. After the decryption, so a repeat is the voice and not another frame's key stream.
// Speaker only: the Voice Replay / Voice Relay store keeps the frames as they came off the air.
static conceal_t dmr_conceal;
static uint8_t vfill;			// bursts filled in since the last one that came
static void play_bits(uint8_t bits[49], int r, int e0)
{
	static int16_t pcm[CODEC_FRAME];
	if (conceal_ambe(&dmr_conceal, bits, r, e0) == CONCEAL_MUTE) memset(pcm, 0, sizeof pcm);
	else codec_decode(bits, pcm);
	voice_out(pcm);
}
static void fc_poll(void)
{
	if (!fc_rxready) return;
	if (farm_check_opts && !(farm_check_opts() & 0x20) && radio_fc_find) {
		uint8_t t[FC_TRAIL]; memset(t, 0, sizeof t); memcpy(t, fc_rxq, 9);
		fc_chan_t c;
		int found = radio_fc_find(t[0], &c);
		fc_record(fc_rxpeer, t[0], fc_compare(found ? &c : 0, t));
	}
	fc_rxready = 0;
}
void dmr_poll(void)
{
	fc_poll();
	if (!active) return;
	(void)dmr_data_busy();
	sys_stuck_check();
	if (dd_c && board_ticks() - dd_t > 10000u * TICK_MS) dd_c = 0;	// 1.5 (the tick count comes round in 51 s)
	if (vrelay_txing) {
		if (!txing) { vrelay_txing = 0; farm_vrelay_tx_done(); }
		else {
			uint8_t f9[9], bits[49];
			while ((uint32_t)(tq_head - tq_tail) < TQ - 2u) {
				if (!farm_vrelay_tx_next(f9)) {
					if (tq_head == tq_tail) {
						vrelay_txing = 0;
						dmr_tx(0, 0, 0, 0, 0, 0);
						farm_vrelay_tx_done();
						return;
					}
					break;
				}
				ambe_decode(f9, bits);
				uint8_t *q = tq[tq_head % TQ]; memset(q, 0, 9);
				for (int i = 0; i < 49; i++) if (bits[i]) q[i >> 3] |= (uint8_t)(0x80 >> (i & 7));
				WX_SYNC(); tq_head++;
			}
			tx_watch();
			return;
		}
	}
	if (txing) {					// encode whole 20 ms frames as the mic delivers them
		if (farm_replay_playing()) { farm_replay_abort(); voice_stop(); }
		while (mic_head - mic_tail >= CODEC_FRAME && tq_head - tq_tail < TQ) {
			static int16_t pcm[CODEC_FRAME];
			static uint8_t bits[49];
			for (int i = 0; i < CODEC_FRAME; i++) pcm[i] = micq[(mic_tail + (uint32_t)i) & (MQ - 1)];
			WX_SYNC(); mic_tail += CODEC_FRAME;
			miclimit_block(&mic_lim, MIC_GAIN_Q8, pcm, pcm, CODEC_FRAME);
			codec_encode(pcm, bits);
			uint8_t *q = tq[tq_head % TQ]; memset(q, 0, 9);
			for (int i = 0; i < 49; i++) if (bits[i]) q[i >> 3] |= (uint8_t)(0x80 >> (i & 7));
			WX_SYNC(); tq_head++;
		}
		tx_watch();
		return;
	}
	// 1.8-homestead14: abort local Voice Replay immediately if real RF voice arrives
	if (vq_head != vq_tail && farm_replay_playing()) { farm_replay_abort(); voice_stop(); }
	while (vq_head != vq_tail) {			// decode voice bursts: three frames each
		if (dmr_call.filtered) { WX_SYNC(); vq_tail++; continue; }	// 1.1.3: a group not in the receive list: dropped
		if (!voice_room_frames(3)) break;
		if (!voice_guard_checked && dmr_call.src) {
			farm_guard_note_voice(dmr_call.src, crypt_rx_state(), crypt_rx_mi(), enc_farm_ch(), dmr_diag.lvl, board_ticks() / TICK_MS);
			voice_guard_checked = 1;
		}
		if (dmr_call.seq != replay_last_seq) {
			replay_last_seq = dmr_call.seq;
			farm_replay_rx_start(dmr_call.src, board_ticks() / TICK_MS);
			farm_vrelay_on_call_start(dmr_call.src, dmr_call.dst, dmr_call.group,
			                          crypt_rx_state() == 1, rx_lc_relayed, enc_farm_ch(), dmr_my_id);
			if (crypt_rx_state() == 1 && crypt_rx_matched_slot() == 2) dmr_key_adopted_flag = 1;
		}
		const uint8_t *b = vq[vq_tail % VQ];
		int burst = vqb[vq_tail % VQ];
		for (int f = 0; f < 3; f++) {
			static uint8_t bits[49];
			int e0 = 0, r = ambe_decode_e0(b + 9 * f, bits, &e0);	// PR #294
			if (r < 0) dmr_stats.bad_frames++;
			if (!crypt_rx_frame(bits, burst, f)) {			// encrypted without our key: quiet
				static const int16_t quiet[CODEC_FRAME];
				conceal_reset(&dmr_conceal);
				voice_out(quiet);
			} else {
				if (crypt_rx_state() == 1) {
					uint8_t f9[9];
					ambe_encode(bits, f9);		// stored before the repair, so the store keeps what came
					farm_replay_rx_frame(f9);
				} else {
					farm_replay_rx_frame(b + 9 * f);
				}
				play_bits(bits, r, e0);
			}
		}
		WX_SYNC(); vq_tail++; vfill = 0;	// (read before it is given back)
		playing = 1;
	}
	// 1.8-homestead14: non-disruptive idle RSSI sample on classic section A (section B uses b_watch)
	if (rf.section == 'A' && !txing && !dmr_call.active) {
		uint32_t now_a = board_ticks();
		if (now_a - a_rssi_t >= 100u * TICK_MS) {
			a_rssi_t = now_a;
			uint32_t p = irq_off();
			int lvl = rf_dmr_level();
			irq_restore(p);
			dmr_diag.lvl = (int16_t)lvl;
		}
	}
	voice_idle_check();
	// 1.1.2: the interrupt's two stamps first, the time after them. With the time read first, a burst's interrupt
	// landing before the stamps were read put them after it: the differences went negative (huge, unsigned) and a call
	// in full flow was ended and the receiver restarted (the cable's frames were lost the same way, port.c)
	uint32_t p = irq_off();
	uint32_t lv = last_voice_t, lb = last_burst_t, now = board_ticks();
	if (now - lv > 2000u * TICK_MS) { lv = now - 2000u * TICK_MS; last_voice_t = lv; }	// 1.1.3: never older than 2 s (the
	if (now - lb > 2000u * TICK_MS) { lb = now - 2000u * TICK_MS; last_burst_t = lb; }	// count wraps every 51 s: read as new)
	// 1.1.3: a call is over one second after its last voice burst (or its LC, with no voice yet), whatever else the slot
	if (dmr_call.active && now - lv > 1000u * TICK_MS) { dmr_call.active = 0; crypt_rx_new(0); voice_slot = -1; farm_vrelay_on_call_end(); }
	if (!txing && following && now - lb > 390u * TICK_MS) rx_restart();
	else if (!txing && !following && stale_armed && now - stale_t > 600u * TICK_MS) { dmr_diag.stale++; rx_restart(); }
	irq_restore(p);
	// PR #294: a burst 20 ms overdue in a call: its three frames filled in (repeat, then silence), two bursts at most.
	// Not while a local Voice Replay plays, and not for a filtered group
	if (vq_head == vq_tail && !dmr_call.filtered && !farm_replay_playing()) {
		if (dmr_call.active) {
			if (vfill < 2 && dmr_conceal.have && now - lv > (80u + 60u * vfill) * TICK_MS && voice_room_frames(3)) {
				static uint8_t bits[49];
				vfill++;
				for (int f = 0; f < 3; f++) play_bits(bits, -1, -1);
			}
		} else if (now - lv > 200u * TICK_MS) conceal_reset(&dmr_conceal);	// the next call starts with nothing to repeat
	}
	b_watch();
}
void dmr_bset_set(int s)
{
	if (s < 0 || s > 4) return;
	dmr_bset = (uint8_t)s;
	if (!active || txing || rf.section != 'B') return;
	uint32_t p = irq_off();
	b_nosync_ms = 0; b_good = 0;
	b_apply(s ? s : 1); rx_restart();
	irq_restore(p);
}
uint32_t dmr_phase_now(void) { return active ? C7(0x128) : 0; }


// 1.8-homestead14: Local AMBE+2 Last-Call Voice Replay (zero RF TX!)
void dmr_replay_poll(void)
{
	if (!farm_replay_playing()) return;
	if (txing || (active && vq_head != vq_tail)) {
		farm_replay_abort();
		voice_stop();
		return;
	}
	if (!codec_ready()) {
		farm_replay_abort();
		return;
	}
	static uint8_t f9[9], bits[49];
	static int16_t pcm[CODEC_FRAME];
	while (voice_room_frames(1) && farm_replay_next(f9)) {
		int e0 = 0;
		ambe_decode_e0(f9, bits, &e0);
		codec_decode(bits, pcm);
		voice_out(pcm);
	}
}
extern uint32_t dmr_pos_last_id;
extern dmr_ev_t dmr_ev;						// acknowledged, P a radio check, Q our check answered, G/N GPS ping reply (fix / no fix)
