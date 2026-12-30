// SPDX-License-Identifier: GPL-3.0-or-later
#include "fleetcheck.h"
#include <string.h>

static fc_entry_t tab[FC_ENTRIES];
static uint8_t replace;

static char norm(char c)
{
	if (c >= 'a' && c <= 'z') return (char)(c - 'a' + 'A');
	return c;
}
static int eq(const char *a, const char *b)
{
	while (*a && *b && norm(*a) == norm(*b)) { a++; b++; }
	while (*a == ' ') a++;
	return !*a && !*b;
}
static uint32_t crc(uint32_t h, const void *p, int n)
{
	const uint8_t *b = (const uint8_t *)p;
	for (int i = 0; i < n; i++) {
		h ^= b[i];
		for (int k = 0; k < 8; k++) h = (h >> 1) ^ (0xEDB88320u & (0u - (h & 1u)));
	}
	return h;
}
static uint32_t field(int tag, uint32_t v)
{
	uint8_t b[5] = { (uint8_t)tag, (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
	return ~crc(0xFFFFFFFFu, b, 5);
}
int fc_named_id(const char *name)
{
	static const char *const a[4] = { "VH1", "VH2", "UH1", "UH2" };
	static const char *const b[4] = { "VHF1", "VHF2", "UHF1", "UHF2" };
	if (!name) return -1;
	for (int i = 0; i < 4; i++) if (eq(name, a[i]) || eq(name, b[i])) return i;
	uint32_t h = 0xFFFFFFFFu;
	for (int i = 0; name[i] && i < 16; i++) { char c = norm(name[i]); h = crc(h, &c, 1); }
	return 4 + (int)((~h) % 252u);
}
// trailer: [0] channel, [1..6] one byte per field, [7..8] CRC of all settings,
// [9] 'W', [10] 'F', [11] checksum of the trailer
void fc_encode(const fc_chan_t *c, uint8_t o[FC_TRAIL])
{
	o[0] = c->id;
	o[1] = (uint8_t)field(1, c->rx);
	o[2] = (uint8_t)field(2, c->tx);
	o[3] = (uint8_t)field(3, c->cc & 15);
	o[4] = (uint8_t)field(4, c->ts == 2 ? 2 : 1);
	o[5] = c->enc ? 1 : 0;
	uint32_t k = 0xFFFFFFFFu;
	if (c->enc) for (int i = 0; i < 12 && c->fp[i]; i++) k = crc(k, &c->fp[i], 1);
	o[6] = c->enc ? (uint8_t)~k : 0;
	uint32_t all = ~crc(0xFFFFFFFFu, o, 7);
	for (int i = 0; i < 4; i++) { uint8_t b = (uint8_t)(k >> (8 * i)); all = crc(all, &b, 1); }
	all = ~all;
	o[7] = (uint8_t)all; o[8] = (uint8_t)(all >> 8);
	o[9] = 'W'; o[10] = 'F';
	uint8_t s = 0x5A;
	for (int i = 0; i < 11; i++) s = (uint8_t)((s << 1 | s >> 7) ^ o[i]);
	o[11] = s;
}
int fc_is_trailer(const uint8_t *u, int n)
{
	if (!u || n < FC_TRAIL + 5) return 0;
	const uint8_t *o = u + n - FC_TRAIL;
	if (o[9] != 'W' || o[10] != 'F') return 0;
	uint8_t s = 0x5A;
	for (int i = 0; i < 11; i++) s = (uint8_t)((s << 1 | s >> 7) ^ o[i]);
	return s == o[11];
}
int fc_compare(const fc_chan_t *local, const uint8_t t[FC_TRAIL])
{
	if (!local) return FC_MISSING;
	uint8_t m[FC_TRAIL];
	fc_encode(local, m);
	int d = 0;
	for (int i = 0; i < 6; i++) if (m[i + 1] != t[i + 1]) d |= 1 << i;
	if (!d && (m[7] != t[7] || m[8] != t[8])) d = FC_OTHER;
	return d;
}
void fc_reset(void) { memset(tab, 0, sizeof tab); replace = 0; }
int fc_record(int peer, uint8_t ch, int diff)
{
	if (peer < 0 || peer >= 5) return 0;
	int at = -1, free = -1;
	for (int i = 0; i < FC_ENTRIES; i++) {
		if (tab[i].peer1 == peer + 1 && tab[i].ch == ch) { at = i; break; }
		if (!tab[i].peer1 && free < 0) free = i;
	}
	int notice = 0;
	if (at < 0) {
		if (free >= 0) at = free;
		else {
			// keep a mismatch in preference to a match when replacing
			int pick = -1;
			for (int k = 0; k < FC_ENTRIES; k++) {
				int i = (replace + k) % FC_ENTRIES;
				if (!tab[i].diff) { pick = i; break; }
			}
			if (pick < 0) pick = replace;
			at = pick; replace = (uint8_t)((at + 1) % FC_ENTRIES);
		}
		tab[at].peer1 = (uint8_t)(peer + 1); tab[at].ch = ch; tab[at].diff = 0; tab[at].flags = 0;
	}
	if (diff && tab[at].diff != (uint8_t)diff) { notice = 1; tab[at].flags = 1; }
	if (!diff) tab[at].flags = 0;
	tab[at].diff = (uint8_t)diff;
	return notice;
}
int fc_count(void) { int n = 0; for (int i = 0; i < FC_ENTRIES; i++) if (tab[i].peer1) n++; return n; }
const fc_entry_t *fc_get(int i)
{
	for (int k = 0; k < FC_ENTRIES; k++) if (tab[k].peer1 && i-- == 0) return &tab[k];
	return 0;
}
extern int radio_fc_find(uint8_t id, fc_chan_t *out) __attribute__((weak));
void fc_text(const fc_entry_t *e, char *out)
{
	static const char *const nm[4] = { "VH1", "VH2", "UH1", "UH2" };
	char other[17] = "CH";
	const char *ch = other;
	if (e->ch < 4) ch = nm[e->ch];
	else if (radio_fc_find) {
		fc_chan_t c;
		if (radio_fc_find(e->ch, &c)) { memcpy(other, c.name, 9); other[9] = 0; }
	}
	char *p = out;
	*p++ = 'R'; *p++ = (char)('0' + e->peer1); *p++ = ':'; *p++ = ' ';
	while (*ch) *p++ = *ch++;
	*p++ = ' ';
	const char *s;
	switch (e->diff) {
	case 0: s = "OK"; break;
	case FC_RX: s = "RX freq differs"; break;
	case FC_TX: s = "TX freq differs"; break;
	case FC_RX | FC_TX: s = "freq differs"; break;
	case FC_CC: s = "cc differs"; break;
	case FC_TS: s = "timeslot differs"; break;
	case FC_ENC: s = "encryption differs"; break;
	case FC_KEY: s = "key differs"; break;
	case FC_MISSING: s = "channel missing"; break;
	default: s = "settings differ"; break;
	}
	strcpy(p, s);
}
int fc_notice(char *out)
{
	for (int i = 0; i < FC_ENTRIES; i++) if (tab[i].peer1 && (tab[i].flags & 1)) {
		tab[i].flags = 0; fc_text(&tab[i], out); return 1;
	}
	return 0;
}
