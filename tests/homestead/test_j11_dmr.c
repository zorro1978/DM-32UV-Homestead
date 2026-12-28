// 1.8-homestead11 unit test: LRRP GPS ping TX/RX, auto-reply, anti-loop, no-fix, req_id 0x51 safety, Share GPS bypass, distance/bearing all 8 octants
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define key_t wavex_key_t
#include "rf.h"
#include "board.h"
#include "c7000.h"
#include "crypt.h"
#include "codec.h"
#include "voice.h"
#include "dmr.h"
#include "geo.h"
#include "gps.h"

static uint32_t sim_ticks = 100000000u;
uint32_t board_ticks(void) { return sim_ticks; }
void delay_ms(uint32_t ms) { sim_ticks += ms; }
void delay_us(uint32_t us) { (void)us; }

rf_status_t rf = { 'A', 446000000, 0, 0, 55, 0, -90, 0, 0, 0, 0, 0 };
gps_t gps;
uint8_t c7_reg[0x1000];
volatile uint8_t c7_txram[64], c7_rxram[64];

int tx_policy_ok(uint32_t hz, int dig) { (void)hz; (void)dig; return 1; }
void rf_dmr(int on, uint32_t hz) { (void)on; rf.hz = hz; }
void rf_dmr_tx_setup(uint32_t hz, int pwr) { (void)hz; (void)pwr; }
int rf_dmr_key(int on) { (void)on; return 1; }

volatile uint16_t c7_mic_pk;
void c7_dmr_cc(int cc, int any) { (void)cc; (void)any; }
void c7_dmr_enter(uint8_t tx_center, uint16_t modcal, int cc, int any) { (void)tx_center; (void)modcal; (void)cc; (void)any; }
void c7_dmr_leave(void) {}
void c7_rx_way(void) {}
void t3_rx(int dtype, const volatile uint8_t *b, int crc_ok, int slot) { (void)dtype; (void)b; (void)crc_ok; (void)slot; }
void ambe_encode(const uint8_t bits[49], uint8_t frame[9]) { (void)bits; memset(frame, 0, 9); }
int ambe_decode(const uint8_t frame[9], uint8_t bits[49]) { (void)frame; memset(bits, 0, 49); return 0; }
int voice_room_frames(int frames) { (void)frames; return 1; }
void voice_out(const int16_t *pcm) { (void)pcm; }
void voice_idle_check(void) {}
void voice_init(void) {}
int rf_dmr_level(void) { return -85; }
uint16_t cal_modcal(uint32_t hz) { (void)hz; return 0; }
uint8_t cal_tx_center(void) { return 0; }
void irq_set(int n, void (*fn)(void)) { (void)n; (void)fn; }
void irq_enable(int n, int on) { (void)n; (void)on; }
void irq_on(void) {}

void rf_dmr_b_reset(void) {}
void rf_dmr_b_set(int af_stock, int afc_on) { (void)af_stock; (void)afc_on; }
int rf_rssi(void) { return -85; }
int codec_ready(void) { return 1; }
void codec_decode(const uint8_t *in, int16_t *out) { (void)in; memset(out, 0, 160 * 2); }
void codec_encode(const int16_t *in, uint8_t *out) { (void)in; memset(out, 0, 9); }
void voice_put(const int16_t *pcm, int n) { (void)pcm; (void)n; }
int voice_get(int16_t *pcm, int n) { memset(pcm, 0, (size_t)n * 2); return n; }
void voice_stop(void) {}
void voice_rx_end(void) {}
void voice_tx_start(void) {}
void voice_tx_stop(void) {}
int crypt_tx_on(void) { return 0; }
uint8_t crypt_tx_begin(uint32_t seed, uint8_t pi[10], uint32_t dst) { (void)seed; (void)pi; (void)dst; return 0; }
void crypt_tx_frame(uint8_t *bits, int sf, int fn) { (void)bits; (void)sf; (void)fn; }
void crypt_tx_late(uint8_t *v27, int sf, int n) { (void)v27; (void)sf; (void)n; }
void crypt_rx_new(int enc) { (void)enc; }
void crypt_rx_call(int enc) { (void)enc; }
void crypt_rx_pi(const volatile uint8_t *pi) { (void)pi; }
void crypt_rx_burst_a(uint32_t ms) { (void)ms; }
int crypt_rx_frame(uint8_t *bits, int b, int f) { (void)bits; (void)b; (void)f; return 1; }
int crypt_rx_state(void) { return 0; }
void led_rx(int on) { (void)on; }
void led_tx(int on) { (void)on; }
void c7_init(uint8_t tx_center) { (void)tx_center; }
void c7_dmr_init(void) {}
void c7_write(uint16_t a, uint8_t v) { if (a < sizeof c7_reg) c7_reg[a] = v; }
uint8_t c7_read(uint16_t a) { return a < sizeof c7_reg ? c7_reg[a] : 0; }
void c7_tx_write(const uint8_t *d, int n) { memcpy((void*)c7_txram, d, (size_t)n); }
void c7_rx_read(uint8_t *d, int n) { memcpy(d, (const void*)c7_rxram, (size_t)n); }

static uint32_t fake_regs[0x2000];
volatile uint32_t *host_reg(uint32_t a) { return &fake_regs[(a >> 2) & 0x1FFF]; }
#include "hw.h"
#undef REG
#define REG(a) (*host_reg((uint32_t)(a)))
uint32_t irq_off(void) { return 0; }
void irq_restore(uint32_t p) { (void)p; }
#include "dmr.c"
#undef key_t

static int fails = 0;
#define CHECK(cond, msg) do { if (cond) printf("  PASS: %s\n", msg); else { printf("  FAIL: %s\n", msg); fails++; } } while (0)
static int iabs32(int32_t x) { return x < 0 ? -x : x; }

static void deliver_tx_to_rx(uint8_t saved_bd[48][12], uint8_t saved_bt[48], int saved_nb) {
    for (int i = 0; i < saved_nb; i++) {
        if (saved_bt[i] == 0x60) data_header(saved_bd[i]);
        else if (saved_bt[i] == 0x70) data_block(saved_bd[i], 12);
    }
    last_burst_t = board_ticks();
}

int main(void) {
    active = 1; txing = 0; want_ts = 1; repeater = 0;

    printf("=== 1. LRRP 0x05 GPS Ping Encode ===\n");
    dmr_set_my_id(1000001);
    int ok = dmr_send_gps_ping(446000000, 1, 1000002, 1000001);
    CHECK(ok == 1, "dmr_send_gps_ping() succeeded");
    int pre_cnt = 0, hdr_idx = -1;
    for (int i = 0; i < nb; i++) {
        if (bt[i] == 0x30) pre_cnt++;
        if (bt[i] == 0x60 && hdr_idx < 0) hdr_idx = i;
    }
    CHECK(pre_cnt == 16, "exactly 16 preamble CSBKs for DW/battery-saver wake");
    CHECK(hdr_idx == 16, "data header immediately follows 16 preambles");
    uint32_t hdr_dst = (uint32_t)bd[hdr_idx][2] << 16 | bd[hdr_idx][3] << 8 | bd[hdr_idx][4];
    uint32_t hdr_src = (uint32_t)bd[hdr_idx][5] << 16 | bd[hdr_idx][6] << 8 | bd[hdr_idx][7];
    CHECK(hdr_dst == 1000002 && hdr_src == 1000001 && !(bd[hdr_idx][0] & 0x80), "private call dst=1000002 src=1000001");

    uint8_t ping_bd[48][12], ping_bt[48]; int ping_nb = nb;
    memcpy(ping_bd, bd, sizeof ping_bd); memcpy(ping_bt, bt, sizeof ping_bt);
    txing = 0;

    printf("=== 2. Non-Matching DMR ID Ignored ===\n");
    dmr_set_my_id(1000003);
    gps_rep_to = 0; gps_rep_sent = 0;
    deliver_tx_to_rx(ping_bd, ping_bt, ping_nb);
    sim_ticks += (200u) * TICK_MS;
    CHECK(gps_rep_to == 0, "Radio 3 ignores ping addressed to Radio 2");
    CHECK(dmr_gps_reply_poll(446000000, 1, 1, 1, 4001380, -8735160) == 0, "Radio 3 sends no reply");

    printf("=== 3. Self-Ping Ignored ===\n");
    dmr_set_my_id(1000001);
    ok = dmr_send_gps_ping(446000000, 1, 1000001, 1000001);
    uint8_t self_bd[48][12], self_bt[48]; int self_nb = nb;
    memcpy(self_bd, bd, sizeof self_bd); memcpy(self_bt, bt, sizeof self_bt);
    txing = 0;
    deliver_tx_to_rx(self_bd, self_bt, self_nb);
    sim_ticks += (200u) * TICK_MS;
    CHECK(gps_rep_to == 0, "self-ping (src == my_id) ignored");

    printf("=== 4. Matching DMR ID Auto-Reply (With GPS Fix, Bypassing Share GPS Throttle) ===\n");
    dmr_set_my_id(1000002);
    gps_rep_to = 0; gps_rep_sent = 0;
    deliver_tx_to_rx(ping_bd, ping_bt, ping_nb);
    CHECK(gps_rep_to == 1000001, "Radio 2 queued GPS reply to Radio 1");
    sim_ticks += (50u) * TICK_MS;
    CHECK(dmr_gps_reply_poll(446000000, 1, 1, 1, 4001380, -8735160) == 0, "waits for 120ms RX->TX turnaround");
    sim_ticks += (100u) * TICK_MS;
    ok = dmr_gps_reply_poll(446000000, 1, 1, 1, 4001380, -8735160);
    CHECK(ok == 1, "Radio 2 auto-replied with LRRP 0x07 + 0x51 fix");
    uint8_t rep_bd[48][12], rep_bt[48]; int rep_nb = nb;
    memcpy(rep_bd, bd, sizeof rep_bd); memcpy(rep_bt, bt, sizeof rep_bt);
    txing = 0;

    printf("=== 5. Anti-Loop / 5-Second Rate-Limit Guard ===\n");
    sim_ticks += (2000u) * TICK_MS;
    deliver_tx_to_rx(ping_bd, ping_bt, ping_nb);
    CHECK(gps_rep_to == 0, "second ping within 5s blocked by anti-loop guard");
    sim_ticks += (3500u) * TICK_MS;
    deliver_tx_to_rx(ping_bd, ping_bt, ping_nb);
    CHECK(gps_rep_to == 1000001, "ping after 5s guard window accepted");
    gps_rep_to = 0;

    printf("=== 6. Requester Receives LRRP 0x07 Fix -> Cache + Event G ===\n");
    dmr_set_my_id(1000001);
    uint32_t seq_before = dmr_ev.seq, pos_seq_before = dmr_pos_seq;
    deliver_tx_to_rx(rep_bd, rep_bt, rep_nb);
    const dmr_pos_t *p = dmr_pos_of(1000002);
    CHECK(p != 0, "Radio 2 position cached in dmr_pos[]");
    CHECK(dmr_pos_seq == pos_seq_before + 1, "dmr_pos_seq incremented");
    CHECK(p && iabs32(p->lat_e5 - 4001380) <= 2 && iabs32(p->lon_e5 - (-8735160)) <= 2, "decoded lat/lon accurate within 0.00002 deg");
    CHECK(dmr_ev.seq == seq_before + 1 && dmr_ev.kind == 'G' && dmr_ev.from == 1000002, "dmr_ev emitted kind='G' from 1000002");

    printf("=== 7. No-Fix Handling (LRRP 0x07 + 0x37 0x06 -> Event N, No Cache Pollution) ===\n");
    dmr_set_my_id(1000002);
    sim_ticks += (6000u) * TICK_MS;
    deliver_tx_to_rx(ping_bd, ping_bt, ping_nb);
    sim_ticks += (150u) * TICK_MS;
    ok = dmr_gps_reply_poll(446000000, 1, 1, 0, 0, 0);
    CHECK(ok == 1, "Radio 2 auto-replied with LRRP 0x07 no-fix status");
    uint8_t nf_bd[48][12], nf_bt[48]; int nf_nb = nb;
    memcpy(nf_bd, bd, sizeof nf_bd); memcpy(nf_bt, bt, sizeof nf_bt);
    txing = 0;

    dmr_set_my_id(1000001);
    sim_ticks += (2000u) * TICK_MS;
    seq_before = dmr_ev.seq; pos_seq_before = dmr_pos_seq;
    deliver_tx_to_rx(nf_bd, nf_bt, nf_nb);
    CHECK(dmr_pos_seq == pos_seq_before, "no-fix reply did NOT pollute dmr_pos[]");
    CHECK(dmr_ev.seq == seq_before + 1 && dmr_ev.kind == 'N' && dmr_ev.from == 1000002, "dmr_ev emitted kind='N' from 1000002");

    printf("=== 8. Request ID Containing 0x51 Byte Safety ===\n");
    dmr_set_my_id(1000001);
    gps_req_seq = 0x50;
    ok = dmr_send_gps_ping(446000000, 1, 1000002, 1000001);
    uint8_t p51_bd[48][12], p51_bt[48]; int p51_nb = nb;
    memcpy(p51_bd, bd, sizeof p51_bd); memcpy(p51_bt, bt, sizeof p51_bt);
    txing = 0;
    dmr_set_my_id(1000002);
    sim_ticks += (6000u) * TICK_MS;
    deliver_tx_to_rx(p51_bd, p51_bt, p51_nb);
    CHECK(gps_rep_id[3] == 0x51, "target captured req_id ending in 0x51");
    sim_ticks += (150u) * TICK_MS;
    ok = dmr_gps_reply_poll(446000000, 1, 1, 1, 4003280, -8726860);
    uint8_t r51_bd[48][12], r51_bt[48]; int r51_nb = nb;
    memcpy(r51_bd, bd, sizeof r51_bd); memcpy(r51_bt, bt, sizeof r51_bt);
    txing = 0;
    dmr_set_my_id(1000001);
    sim_ticks += (2000u) * TICK_MS;
    deliver_tx_to_rx(r51_bd, r51_bt, r51_nb);
    p = dmr_pos_of(1000002);
    CHECK(p && iabs32(p->lat_e5 - 4003280) <= 2 && iabs32(p->lon_e5 - (-8726860)) <= 2, "0x51 inside req_id was NOT misparsed as Point-2D");

    printf("=== 9. Distance & Bearing Across All 8 Compass Directions / 4 Quadrants ===\n");
    int32_t base_la = 4000000, base_lo = -8733670;
    struct { int32_t dla, dlo; const char *want_dir; } dirs[8] = {
        { +2000,     0, "N"  }, { +2000, +2600, "NE" },
        {     0, +2600, "E"  }, { -2000, +2600, "SE" },
        { -2000,     0, "S"  }, { -2000, -2600, "SW" },
        {     0, -2600, "W"  }, { +2000, -2600, "NW" },
    };
    static const char *const dir8[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    for (int i = 0; i < 8; i++) {
        int32_t la = base_la + dirs[i].dla, lo = base_lo + dirs[i].dlo;
        int deg = geo_bearing_e5(base_la, base_lo, la, lo);
        const char *got = dir8[((deg + 22) / 45) & 7];
        uint32_t m10 = (uint32_t)((uint64_t)geo_metres_e5(base_la, base_lo, la, lo) * 10 / 1609);
        char msg[80];
        snprintf(msg, sizeof msg, "octant %s -> deg=%d dir=%s dist=%u.%umi", dirs[i].want_dir, deg, got, m10 / 10, m10 % 10);
        CHECK(strcmp(got, dirs[i].want_dir) == 0 && m10 >= 10 && m10 <= 30, msg);
    }

    printf("\nSUMMARY: %d failures\n", fails);
    return fails ? 1 : 0;
}
