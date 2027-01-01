// #333: FM text transmit queue must keep the first packet when a second packet is built.
#include <stdio.h>
#include <string.h>
#include "wxtext.h"

static int capture(const char *t, uint8_t *buf, int maxchunks)
{
	wxt.sending = 0;
	if (!wxtext_send(t)) return -1;
	if (!wxtext_poll(5000, 0)) return -1;
	int chunks = 0;
	for (;;) {
		uint8_t out[36];
		int r = wxtext_chunk(out);
		if (!r) break;
		if (chunks >= maxchunks) return -2;
		memcpy(buf + chunks * 36, out, 36);
		chunks++;
		if (r == 2) break;
	}
	return chunks;
}

int main(void)
{
	int fails = 0, checks = 0;
	wxtext_init(1);
	wxtext_polarity(0);
	uint8_t ref[36 * 80];
	int ref_chunks = capture("A", ref, 80);
	if (ref_chunks <= 0) { printf("reference capture failed %d\n", ref_chunks); return 1; }
	printf("one-packet chunks %d\n", ref_chunks);
	for (int len = 1; len <= 50; len++) {
		char t[51];
		for (int i = 0; i < len; i++) t[i] = (char)('A' + i % 26);
		t[len] = 0;
		uint8_t buf[36 * 120];
		int chunks = capture(t, buf, 120);
		checks++;
		int start_ok = chunks > 0 && memcmp(buf, ref, 36 * 8) == 0;
		int count_ok = len > 25 ? chunks == ref_chunks * 2 : chunks == ref_chunks;
		if (!start_ok || !count_ok) {
			printf("FAIL len %d chunks %d start_ok %d count_ok %d\n", len, chunks, start_ok, count_ok);
			fails++;
		}
	}
	printf("%d lengths checked, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
