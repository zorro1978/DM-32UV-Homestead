// #324 host test: SSDV viewer row drawing (sv_px) for 64x64, 128x128 and 320x240.
// Extracts sv_scale/sv_px from src/ui/ssdv_app.c and checks every pushed piece is <= 32 pixels,
// and that the pixels written match the nearest-neighbour scale.
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint16_t color_t;
#define SV_W 220
#define SV_H 165
#define SV_X 0
#define SV_Y 48
#define SAFE_X 0
#define SAFE_Y 0
#define A_SSDV 1
static int sv_on = 1;
static struct { uint16_t width, height; } sv_img;
static int ui_is_app(int x) { (void)x; return 1; }
static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static color_t fb[400][400];
static int wx, wy, ww, wh, cx, cy, max_piece, pieces;
static void disp_window(int x, int y, int w, int h) { wx = x; wy = y; ww = w; wh = h; cx = 0; cy = 0; }
static void disp_push(const color_t *p, uint32_t n)
{
	pieces++;
	if ((int)n > max_piece) max_piece = (int)n;
	for (uint32_t i = 0; i < n; i++) {
		int x = wx + cx, y = wy + cy;
		if (x >= 0 && x < 400 && y >= 0 && y < 400) fb[y][x] = p[i];
		cx++;
		if (cx >= ww) { cx = 0; cy++; }
	}
}
static int sv_scale(int *num, int *den, int *ox, int *oy)	// fit the image in SV_W x SV_H, keeping its shape
{
	if (!sv_on || !sv_img.width || !sv_img.height) return 0;
	if ((uint32_t)sv_img.width * SV_H >= (uint32_t)sv_img.height * SV_W) { *num = SV_W; *den = sv_img.width; }
	else { *num = SV_H; *den = sv_img.height; }
	*ox = SV_X + (SV_W - sv_img.width * *num / *den) / 2; *oy = SV_Y + (SV_H - sv_img.height * *num / *den) / 2;
	return 1;
}
static void sv_px(int x, int y, int w, int h, const color_t *px)	// an MCU to the screen, scaled
{
	int num, den, ox, oy;
	if (!ui_is_app(A_SSDV) || !sv_scale(&num, &den, &ox, &oy)) return;
	int x0 = x * num / den, x1 = (x + w) * num / den, y0 = y * num / den, y1 = (y + h) * num / den;
	if (x1 <= x0 || y1 <= y0) return;
	static color_t row[32];
	disp_window(SAFE_X + ox + x0, SAFE_Y + oy + y0, x1 - x0, y1 - y0);
	for (int dy = y0; dy < y1; dy++) {
		int sy = dy * den / num - y; if (sy >= h) sy = h - 1;
		// #324: a narrow picture scales one MCU wider than row[32]. Send the scaled row in pieces of at most 32
		// pixels; the display keeps writing where the last piece stopped, so the picture is the same.
		for (int dx = x0; dx < x1; ) {
			int n = x1 - dx; if (n > 32) n = 32;
			for (int i = 0; i < n; i++) { int sx = (dx + i) * den / num - x; if (sx >= w) sx = w - 1; row[i] = px[sy * w + sx]; }
			disp_push(row, (uint32_t)n);
			dx += n;
		}
	}
}

static void one(int W, int H)
{
	memset(fb, 0, sizeof fb);
	max_piece = 0; pieces = 0;
	sv_img.width = (uint16_t)W; sv_img.height = (uint16_t)H;
	int num, den, ox, oy;
	sv_scale(&num, &den, &ox, &oy);
	color_t mcu_store[20 * 16] = {0}; color_t *mcu = mcu_store + 2 * 16 + 2;
	int widest = 0;
	for (int y = 0; y < H; y += 16) for (int x = 0; x < W; x += 16) {
		for (int j = 0; j < 16; j++) for (int i = 0; i < 16; i++)
			mcu[j * 16 + i] = (color_t)(((y + j) * 257 + (x + i) * 13 + 1) & 0xFFFF);
		int x0 = x * num / den, x1 = (x + 16) * num / den;
		if (x1 - x0 > widest) widest = x1 - x0;
		sv_px(x, y, 16, 16, mcu);
	}
	CHECK(max_piece <= 32, "%dx%d: a piece of %d pixels", W, H, max_piece);
	CHECK(pieces > 0, "%dx%d: nothing drawn", W, H);
	int bad = 0, seen = 0;
	int dw = W * num / den, dh = H * num / den;
	for (int dy = 0; dy < dh; dy++) for (int dx = 0; dx < dw; dx++) {
		int mx = 0, my = 0;
		for (int x = 0; x < W; x += 16) { int a = x * num / den, b = (x + 16) * num / den; if (dx >= a && dx < b) mx = x; }
		for (int y = 0; y < H; y += 16) { int a = y * num / den, b = (y + 16) * num / den; if (dy >= a && dy < b) my = y; }
		int sx = dx * den / num - mx, sy = dy * den / num - my;
		if (sx >= 16) sx = 15;
		if (sy >= 16) sy = 15;
		int idx = sy * 16 + sx;
		color_t want = 0;
		if (idx >= 0) {
			int psy = idx / 16, psx = idx % 16;
			want = (color_t)(((my + psy) * 257 + (mx + psx) * 13 + 1) & 0xFFFF);
		}
		color_t got = fb[oy + dy][ox + dx];
		if (got) seen++;
		if (got != want) bad++;
	}
	CHECK(bad == 0, "%dx%d: %d pixels differ from the scaled picture", W, H, bad);
	CHECK(seen > dw * dh / 2, "%dx%d: only %d pixels written", W, H, seen);
	printf("ssdv %dx%d: widest scaled MCU %d, largest piece %d, pieces %d, mismatches %d\n", W, H, widest, max_piece, pieces, bad);
}
int main(void)
{
	one(64, 64);
	one(128, 128);
	one(320, 240);
	if (fails) { printf("ssdv324: %d of %d checks FAILED\n", fails, checks); return 1; }
	printf("ssdv324: %d checks passed (64x64, 128x128, 320x240)\n", checks);
	return 0;
}
