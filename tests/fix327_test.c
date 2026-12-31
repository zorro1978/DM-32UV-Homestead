#define main dmr_host_main
#include "dmr_host.c"
#undef main

static int sent_replies(void)
{
	int n = 0;
	for (int i = 0; i < 12; i++) {
		uint8_t q[10] = { 0x80 | 0x24, 0x00, 0x00, 0x80, ID3(3187654), ID3(3100001) };
		csbk_in(q);
		run_ms(90);
		if (dmr_reply_poll(441000000, 0, 1) == 1) n++;
		dmr_tx_cleanup();
		run_ms(5);
	}
	return n;
}

static void farm_pkt(uint32_t me, uint32_t him, const uint8_t *data, int dn)
{
	uint8_t ip[200];
	int n = udp_text(ip, me, him, 4002, data, dn);
	sender_on();
	packet_in(0, me, him, 1, ip, n);
	run_ms(80);
}

#include "../src/fleetcheck.h"
static const fc_chan_t test_chan = { .rx = 441000000, .tx = 441000000, .cc = 1, .ts = 1, .enc = 1 };
#define aes_chan_id 0
int radio_fc_find(uint8_t id, fc_chan_t *out) { (void)id; *out = test_chan; return 1; }

int main(void)
{
	memset(host_flash, 0xff, sizeof host_flash);
	if (mmap((void *)0x16000000u, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)0x16000000u ||
	    mmap((void *)0x18000000u, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)0x18000000u) { printf("no memory\n"); return 2; }

	const uint32_t me = 3187654, him = 3100001;
	fresh('A', 0, 1000);
	dmr_set_my_id(me);
	rp_type = 0; tms_to = 0;

	int ok = 0;
	for (int i = 0; i < 10; i++) ok += dmr_auto_reply_allow();
	CHECK(ok == 6, "burst allowed %d of 10", ok);
	CHECK(dmr_auto_reply_allow() == 0, "seventh immediate answer refused");
	idle_ms(2500);
	CHECK(dmr_auto_reply_allow() == 1, "one token back after 2.5 s");
	CHECK(dmr_auto_reply_allow() == 0, "only one token back");
	idle_ms(20000);
	ok = 0;
	for (int i = 0; i < 8; i++) ok += dmr_auto_reply_allow();
	CHECK(ok == 6, "bucket refills to burst 6, got %d", ok);

	idle_ms(20000);
	fresh('A', 0, now_t + 1000);
	dmr_set_my_id(me);
	int flood = sent_replies();
	CHECK(flood <= 6 && flood >= 5, "flood of reply triggers sent %d (burst 6)", flood);

	idle_ms(20000);
	fresh('A', 0, now_t + 1000);
	dmr_set_my_id(me);
	int normal = 0;
	for (int i = 0; i < 3; i++) {
		uint8_t q[10] = { 0x80 | 0x24, 0x00, 0x00, 0x80, ID3(me), ID3(him) };
		csbk_in(q);
		run_ms(90);
		if (dmr_reply_poll(441000000, 0, 1) == 1) normal++;
		run_ms(400);
		dmr_tx_cleanup();
		run_ms(3000);
	}
	CHECK(normal == 3, "normal exchange answered %d of 3", normal);

	farm_bcn_set_enabled(1);
#ifdef FLEET0
	uint32_t member = FLEET0;
#else
	uint32_t member = 1000001u;
#endif
	uint32_t stranger = 3999999u;
	fresh('A', 0, now_t + 1000);
	dmr_set_my_id(me);
	uint32_t seq = dmr_farm_ev.seq;
	uint8_t start[6] = { 'W', 'X', 'B', 1, 1, 0 };
	farm_pkt(me, stranger, start, 6);
	CHECK(!(dmr_farm_ev.seq != seq && dmr_farm_ev.kind == 'B'), "stranger started find beacon: kind %c", dmr_farm_ev.kind);
	seq = dmr_farm_ev.seq;
	farm_pkt(me, member, start, 6);
#ifdef EMPTY_CONTACTS
	CHECK(!(dmr_farm_ev.seq != seq && dmr_farm_ev.kind == 'B'), "no Private Call contacts: nobody starts the find beacon, kind %c", dmr_farm_ev.kind);
#else
	CHECK(dmr_farm_ev.seq != seq && dmr_farm_ev.kind == 'B' && dmr_farm_ev.from == member, "fleet member find beacon: kind %c from %u", dmr_farm_ev.kind, dmr_farm_ev.from);
#endif

	stat_ack_to = 0;
	uint8_t st[6] = { 'W', 'X', 'S', 1, 7, 0 };
	farm_pkt(me, stranger, st, 6);
	CHECK(stat_ack_to == 0, "stranger got a status reply queued to %u", stat_ack_to);
	stat_ack_to = 0;
	farm_pkt(me, member, st, 6);
#ifdef EMPTY_CONTACTS
	CHECK(stat_ack_to == 0, "no Private Call contacts: no status reply, queued to %u", stat_ack_to);
#else
	CHECK(stat_ack_to == member, "fleet status reply queued to %u", stat_ack_to);
#endif

	// AES farm channel with Fleet Guard on: trusted fleet members still use the legacy find, status and mesh packets.
	{
		uint8_t test_key[32];
		memset(test_key, 0x5A, sizeof test_key);	// dummy key for this host test only
#ifdef FLEET0
		const uint32_t aes_me = 1000005u, aes_member = 1000001u, aes_other = 1000002u;
#else
		const uint32_t aes_me = 1000005u, aes_member = 1000001u, aes_other = 1000002u;
#endif
		fresh('A', 0, now_t + 1000);
		dmr_set_my_id(aes_me);
		crypt_set(PRIV_AES256, 0, 1, test_key, 1);
		crypt_set_chan_lock(0);
		farm_guard_set_on(1);
		farm_guard_reset_state();
		farm_mesh_set_on(1);
		farm_mesh_set_hops(3);
		CHECK(enc_farm_ch() && farm_guard_is_on(), "AES farm channel and Fleet Guard are on");

		for (int k = 0; k < 2; k++) for (int locked = 0; locked < 2; locked++) {
			uint32_t from = k == 0 ? aes_member : stranger;
			int want = k == 0;
#ifdef EMPTY_CONTACTS
			want = 0;
#endif
			crypt_set(PRIV_AES256, 0, 1, test_key, locked ? 0 : 1);
			crypt_set_chan_lock(locked ? 1 : 0);
			CHECK(enc_farm_ch(), "AES condition held (locked %d)", locked);

			farm_bcn_target_stop();
			memset(&dmr_farm_ev, 0, sizeof dmr_farm_ev);
			uint8_t find[6] = { 'W', 'X', 'B', 1, (uint8_t)(20 + k * 2 + locked), 0 };
			farm_pkt(aes_me, from, find, sizeof find);
			int started = 0;
			if (dmr_farm_ev.kind == 'B') started = farm_bcn_target_start(dmr_farm_ev.from, now_t / TICK_MS);
			CHECK(started == want && (farm_bcn_target_active(0) != 0) == want,
			      "AES find from %u: started %d, want %d", from, started, want);
			farm_bcn_target_stop();

			fc_reset(); fc_rxready = 0;
			stat_ack_to = 0; stat_ack_sent = 0;
			uint8_t status[6 + FC_TRAIL] = { 'W', 'X', 'S', 1, (uint8_t)(30 + k * 2 + locked), 0 };
			fc_chan_t ch = test_chan;
			ch.id = aes_chan_id;
			fc_encode(&ch, status + 6);
			farm_pkt(aes_me, from, status, sizeof status);
			dmr_poll();
			CHECK(stat_ack_to == (want ? from : 0), "AES status from %u: reply to %u", from, stat_ack_to);
			CHECK(fc_count() == want, "AES Fleet Check from %u: %d entries, want %d", from, fc_count(), want);

			link_ack_to = 0; link_ack_last_t = 0;
			{
				// Link Check is separate from Fleet Check: on AES farm channels it sends authenticated WXL.
				uint8_t lc[14] = { 'W', 'X', 'L', 0x11, 1 };
				uint32_t nonce = (uint32_t)(100 + k * 2 + locked);
				lc[5] = (uint8_t)(nonce >> 24); lc[6] = (uint8_t)(nonce >> 16); lc[7] = (uint8_t)(nonce >> 8); lc[8] = (uint8_t)nonce;
				lc[9] = (uint8_t)nonce;
				CHECK(crypt_farm_seal(from, nonce, 0, lc + 9, 3, lc + 12), "test link check sealed");
				farm_pkt(aes_me, from, lc, sizeof lc);
				CHECK(link_ack_to == (want ? from : 0), "AES authenticated link check from %u: reply to %u", from, link_ack_to);
			}

			for (int m = 0; m < 2; m++) {
				farm_mesh_reset();
				uint8_t pkt[6] = { 'W', 'X', (uint8_t)(m ? 'L' : 'S'), 1, (uint8_t)(40 + k * 4 + locked * 2 + m), 0 };
				int pn = m ? 5 : 6;
				farm_pkt(3888888u, from, pkt, pn);
				farm_mesh_info_t mi; farm_mesh_info(&mi);
				farm_mesh_tx_t out; memset(&out, 0, sizeof out);
				int fwd = farm_mesh_tick(60000, 0, &out);
				CHECK((fwd != 0) == want && (mi.queued != 0) == want,
				      "AES mesh %s from %u: queued %u, forwarded %d, want %d", m ? "WXL" : "WXS", from, mi.queued, fwd, want);
				if (fwd && want) CHECK(out.orig_src == from && out.inner_len == pn && out.inner[2] == pkt[2], "AES mesh content");
			}
		}

#ifndef EMPTY_CONTACTS
		// A fleet member marked untrusted is refused, on AES and on clear channels.
		{
			uint32_t ctr = 0;
			uint8_t mac[4];
			farm_sec_set_commander(1);
			int prepared = farm_sec_prepare_tx(aes_member, aes_other, FARM_SEC_ACT_UNTRUST, &ctr, mac);
			CHECK(prepared && !farm_fleet_is_trusted(aes_other) && farm_fleet_is_member(aes_other) >= 0, "mark fleet member untrusted");
			for (int clear = 0; clear < 2; clear++) {
				if (clear) { crypt_set(PRIV_OFF, 0, 1, test_key, 0); crypt_set_chan_lock(0); }
				memset(&dmr_farm_ev, 0, sizeof dmr_farm_ev);
				uint8_t find[6] = { 'W', 'X', 'B', 1, (uint8_t)(60 + clear), 0 };
				farm_pkt(aes_me, aes_other, find, sizeof find);
				CHECK(dmr_farm_ev.kind != 'B', "untrusted member started find beacon (clear %d)", clear);
				stat_ack_to = 0; stat_ack_sent = 0;
				uint8_t status[6] = { 'W', 'X', 'S', 1, (uint8_t)(70 + clear), 0 };
				farm_pkt(aes_me, aes_other, status, sizeof status);
				CHECK(stat_ack_to == 0, "untrusted member got status reply (clear %d)", clear);
				for (int m = 0; m < 2; m++) {
					farm_mesh_reset();
					uint8_t pkt[6] = { 'W', 'X', (uint8_t)(m ? 'L' : 'S'), 1, (uint8_t)(80 + clear * 2 + m), 0 };
					farm_pkt(3888888u, aes_other, pkt, m ? 5 : 6);
					farm_mesh_info_t mi; farm_mesh_info(&mi);
					CHECK(mi.queued == 0, "untrusted member mesh forwarded (clear %d)", clear);
				}
			}
		}
#endif
		memset(test_key, 0, sizeof test_key);
		crypt_set(PRIV_OFF, 0, 1, test_key, 0);
		crypt_set_chan_lock(0);
	}

	if (fails) { printf("fix327: %d of %d checks FAILED\n", fails, checks); return 1; }
	printf("fix327: %d checks passed\n", checks);
	return 0;
}
