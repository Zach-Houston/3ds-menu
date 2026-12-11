#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static C2D_TextBuf buf;  // text drawn this frame
static C2D_TextBuf mbuf; // scratch for measuring, cleared each time

// Where ui_text_fit cut each string recently, so long names aren't measured every frame.
#define FIT_CACHE 32
static struct { u32 hash; float size, max_w; u16 n; } fit_cache[FIT_CACHE];
static int fit_next;

// The battery (ui_status): ptm:u says a level 0-5, charging and the charger; mcu::HWC, where the
// menu may use it, the percentage. Read every few seconds, not every frame (each is a request
// to a system service).
static bool have_ptmu, have_mcu;
static struct { int pct; bool charging, plugged; u64 read_at; bool read; } batt;

void ui_init(void)
{
	buf = C2D_TextBufNew(4096);
	mbuf = C2D_TextBufNew(256);
	have_ptmu = R_SUCCEEDED(ptmuInit());
	have_mcu = R_SUCCEEDED(mcuHwcInit());
}

void ui_exit(void)
{
	C2D_TextBufDelete(buf);
	C2D_TextBufDelete(mbuf);
	if (have_mcu) mcuHwcExit();
	if (have_ptmu) ptmuExit();
}

static void battery_read(void)
{
	u64 now = svcGetSystemTick();
	if (batt.read && now - batt.read_at < 3ULL * SYSCLOCK_ARM11) return;
	batt.read = true;
	batt.read_at = now;
	u8 v = 0;
	batt.pct = -1;
	if (have_mcu && R_SUCCEEDED(MCUHWC_GetBatteryLevel(&v)) && v <= 100) batt.pct = v;
	else if (have_ptmu && R_SUCCEEDED(PTMU_GetBatteryLevel(&v))) batt.pct = v >= 5 ? 100 : v * 20; // (0-5)
	u8 c = 0;
	bool a = false;
	batt.charging = have_ptmu && R_SUCCEEDED(PTMU_GetBatteryChargeState(&c)) && c == 1;
	batt.plugged = have_ptmu && R_SUCCEEDED(PTMU_GetAdapterState(&a)) && a;
}

float ui_status_width(float size, bool pct)
{
	battery_read();
	float w = ui_text_width("00:00", size);
	if (batt.pct >= 0) w += 2 * 26 * size + 4 + 10 + (pct ? 6 + ui_text_width("100%", size) : 0);
	return w;
}

float ui_status(float right, float y, float size, u32 color, bool with_pct)
{
	battery_read();
	float h = 26 * size, w = 2 * h, x = right - w - 2;  // the body, then its nub on the right
	float by = y + 30 * size * 0.5f - h * 0.5f + size * 2;  // centred on the text's line
	if (batt.pct >= 0) {
		u32 a = color & 0xff000000;
		u32 fill = batt.charging || batt.plugged ? (COL_GOT & 0x00ffffff) | a
		         : batt.pct <= 15 ? C2D_Color32(0xe8, 0x5a, 0x4a, a >> 24) : color;
		const float t = 1.0f;
		ui_rect(x, by, w, t, color);
		ui_rect(x, by + h - t, w, t, color);
		ui_rect(x, by, t, h, color);
		ui_rect(x + w - t, by, t, h, color);
		ui_rect(x + w, by + h * 0.3f, 2, h * 0.4f, color);
		float inner = w - 4 * t;
		float fw = inner * (batt.pct < 8 ? 8 : batt.pct) / 100.0f; // a sliver even when nearly empty
		ui_rect(x + 2 * t, by + 2 * t, fw, h - 4 * t, fill);
		if (with_pct) {
			char pct[8];
			snprintf(pct, sizeof(pct), "%d%%", batt.pct);
			x -= 6;
			ui_text(pct, x, y, size, color, C2D_AlignRight);
			x -= ui_text_width(pct, size);
		}
		x -= 10;
	}
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	char clock[8];
	snprintf(clock, sizeof(clock), "%02d:%02d", tm->tm_hour, tm->tm_min);
	ui_text(clock, x, y, size, color, C2D_AlignRight);
	return x - ui_text_width(clock, size);
}

void ui_frame(void)
{
	C2D_TextBufClear(buf);
}

void ui_text(const char *s, float x, float y, float size, u32 color, u32 flags)
{
	C2D_Text t;
	if (!C2D_TextParse(&t, buf, s)) return;
	C2D_TextOptimize(&t);
	C2D_DrawText(&t, C2D_WithColor | flags, x, y, 0.5f, size, size, color);
}

float ui_text_width(const char *s, float size)
{
	C2D_Text t;
	float w = 0, h = 0;
	C2D_TextBufClear(mbuf);
	if (C2D_TextParse(&t, mbuf, s)) C2D_TextGetDimensions(&t, size, size, &w, &h);
	return w;
}

int ui_wrap(const char *s, float size, float max_w, char (*lines)[UI_WRAP_LEN], int max_lines)
{
	int nl = 0;
	while (*s && nl < max_lines) {
		while (*s == ' ') s++;
		size_t len = strlen(s), fit = 0;
		if (len >= UI_WRAP_LEN) len = UI_WRAP_LEN - 1;
		char tmp[UI_WRAP_LEN];
		for (size_t i = 0; i <= len; i++) {
			if (i < len && s[i] != ' ') continue;
			memcpy(tmp, s, i);
			tmp[i] = 0;
			if (fit && ui_text_width(tmp, size) > max_w) break;
			fit = i;
		}
		if (nl == max_lines - 1 || !fit) fit = len;
		memcpy(lines[nl], s, fit);
		lines[nl][fit] = 0;
		nl++;
		s += fit;
	}
	return nl;
}

// s cut to its first n bytes plus "...", into tmp.
static void cut(char *tmp, const char *s, size_t n)
{
	memcpy(tmp, s, n);
	strcpy(tmp + n, "...");
}

// How many bytes of s fit in max_w with "..." after them; 0 = all of s fits.
static size_t fit_len(const char *s, float size, float max_w)
{
	if (ui_text_width(s, size) <= max_w) return 0;
	char tmp[128];
	size_t len = strlen(s);
	if (len > sizeof(tmp) - 4) len = sizeof(tmp) - 4;
	size_t cuts[sizeof(tmp)]; // where a cut doesn't split a UTF-8 character
	int nc = 0;
	for (size_t i = 1; i < len; i++)
		if ((s[i] & 0xC0) != 0x80) cuts[nc++] = i;
	if (!nc) return len;
	int lo = 0, hi = nc - 1, best = 0;
	while (lo <= hi) { // the longest cut that fits
		int mid = (lo + hi) / 2;
		cut(tmp, s, cuts[mid]);
		if (ui_text_width(tmp, size) <= max_w) {
			best = mid;
			lo = mid + 1;
		} else {
			hi = mid - 1;
		}
	}
	return cuts[best];
}

void ui_text_fit(const char *s, float x, float y, float size, u32 color, u32 flags, float max_w)
{
	u32 h = 2166136261u;
	for (const char *p = s; *p; p++) h = (h ^ (u8)*p) * 16777619u;
	int i = 0;
	while (i < FIT_CACHE && !(fit_cache[i].hash == h && fit_cache[i].size == size && fit_cache[i].max_w == max_w))
		i++;
	if (i == FIT_CACHE) {
		i = fit_next;
		fit_next = (fit_next + 1) % FIT_CACHE;
		fit_cache[i].hash = h;
		fit_cache[i].size = size;
		fit_cache[i].max_w = max_w;
		fit_cache[i].n = fit_len(s, size, max_w);
	}
	size_t n = fit_cache[i].n;
	if (!n) {
		ui_text(s, x, y, size, color, flags);
		return;
	}
	char tmp[128];
	cut(tmp, s, n);
	ui_text(tmp, x, y, size, color, flags);
}

void ui_rect(float x, float y, float w, float h, u32 color)
{
	C2D_DrawRectSolid(x, y, 0.5f, w, h, color);
}

void ui_round_rect(float x, float y, float w, float h, float r, u32 color)
{
	// Two rectangles and four corner circles.
	C2D_DrawRectSolid(x + r, y, 0.5f, w - 2 * r, h, color);
	C2D_DrawRectSolid(x, y + r, 0.5f, w, h - 2 * r, color);
	C2D_DrawCircleSolid(x + r, y + r, 0.5f, r, color);
	C2D_DrawCircleSolid(x + w - r, y + r, 0.5f, r, color);
	C2D_DrawCircleSolid(x + r, y + h - r, 0.5f, r, color);
	C2D_DrawCircleSolid(x + w - r, y + h - r, 0.5f, r, color);
}

// ---- the prompts ----

#define CHIP_H 22
#define CHIP_GLYPH_SIZE 0.55f // the system font's own button symbols, at about their native size
#define CHIP_WORD_SIZE 0.36f  // START, SELECT in a pill
#define CHIP_TEXT_SIZE 0.44f

// The 3DS system font has the HOME Menu's button symbols in its private-use area (as homebrew
// such as hbmenu uses them): A B X Y L R, the D-pad and its directions. A key name becomes its
// symbol; START and SELECT stay words, in a pill.
static const char *glyph_of(const char *key)
{
	static const struct { const char *key, *glyph; } map[] = {
		{"A", "\xEE\x80\x80"}, {"B", "\xEE\x80\x81"}, {"X", "\xEE\x80\x82"}, {"Y", "\xEE\x80\x83"},
		{"L", "\xEE\x80\x84"}, {"R", "\xEE\x80\x85"}, {"L/R", "\xEE\x80\x84\xEE\x80\x85"},
		{"+", "\xEE\x80\x86"},                              // the D-pad
		{"\xE2\x86\x90\xE2\x86\x92", "\xEE\x81\xBE"},       // left/right on it
		{"\xE2\x86\x91\xE2\x86\x93", "\xEE\x81\xBD"},       // up/down on it
	};
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (!strcmp(key, map[i].key)) return map[i].glyph;
	return NULL;
}

static bool is_button_word(const char *key) { return !strcmp(key, "START") || !strcmp(key, "SELECT"); }

float ui_key_width(const char *key)
{
	const char *g = glyph_of(key);
	if (g) return ui_text_width(g, CHIP_GLYPH_SIZE);
	return ui_text_width(key, CHIP_WORD_SIZE) + (is_button_word(key) ? 10 : 0);
}

void ui_key(const char *key, float x, float y, float h, u32 ink, u32 pill_ink)
{
	const char *g = glyph_of(key);
	if (g) {
		ui_text(g, x, y + h / 2 - CHIP_GLYPH_SIZE * 15, CHIP_GLYPH_SIZE, ink, C2D_AlignLeft);
		return;
	}
	if (!is_button_word(key)) { // a note, not a button ("admin")
		ui_text(key, x, y + h / 2 - CHIP_WORD_SIZE * 15, CHIP_WORD_SIZE, COL_TEXT_FAINT, C2D_AlignLeft);
		return;
	}
	float w = ui_text_width(key, CHIP_WORD_SIZE) + 10;
	ui_round_rect(x, y + h / 2 - 8, w, 16, 8, ink);
	ui_text(key, x + w / 2, y + h / 2 - CHIP_WORD_SIZE * 15, CHIP_WORD_SIZE, pill_ink, C2D_AlignCenter);
}

// Where each prompt goes: left to right from (6, 189), a second row 24 lower when one is full.
static int chips_layout(const Chip *c, int n, float *x, float *y, float *w, float *kw)
{
	float cx = 6, cy = CHIPS_Y + 3;
	for (int i = 0; i < n; i++) {
		kw[i] = ui_key_width(c[i].key);
		w[i] = 5 + kw[i] + 5 + ui_text_width(c[i].label, CHIP_TEXT_SIZE) + 9;
		if (cx + w[i] > BOT_W - 6 && cx > 6) {
			cx = 6;
			cy += CHIP_H + 2;
		}
		x[i] = cx;
		y[i] = cy;
		cx += w[i] + 5;
	}
	return n;
}

void ui_chips(const Chip *c, int n)
{
	float x[16], y[16], w[16], kw[16];
	if (n > 16) n = 16;
	chips_layout(c, n, x, y, w, kw);
	ui_rect(0, CHIPS_Y, BOT_W, BOT_H - CHIPS_Y, COL_FOOTER);
	for (int i = 0; i < n; i++) {
		u32 fill = c[i].main ? COL_ACCENT : COL_BUTTON, ink = c[i].main ? COL_ACCENT_INK : COL_TEXT;
		if (!c[i].main) ui_round_rect(x[i], y[i], w[i], CHIP_H, CHIP_H / 2, COL_BUTTON_LINE);
		ui_round_rect(x[i] + (c[i].main ? 0 : 1), y[i] + (c[i].main ? 0 : 1), w[i] - (c[i].main ? 0 : 2),
		              CHIP_H - (c[i].main ? 0 : 2), CHIP_H / 2 - 1, fill);
		ui_key(c[i].key, x[i] + 5, y[i], CHIP_H, ink, fill);
		ui_text(c[i].label, x[i] + 5 + kw[i] + 5, y[i] + CHIP_H / 2 - CHIP_TEXT_SIZE * 15, CHIP_TEXT_SIZE, ink, C2D_AlignLeft);
	}
}

u32 ui_chips_touch(const Chip *c, int n, u32 down, const touchPosition *t)
{
	if (!(down & KEY_TOUCH) || t->py < CHIPS_Y) return 0;
	float x[16], y[16], w[16], kw[16];
	if (n > 16) n = 16;
	chips_layout(c, n, x, y, w, kw);
	for (int i = 0; i < n; i++)
		if (t->px >= x[i] && t->px < x[i] + w[i] && t->py >= y[i] - 2 && t->py < y[i] + CHIP_H + 2) return c[i].mask;
	return 0;
}

void ui_kv(float y, const char *label, const char *value)
{
	ui_text(label, 14, y, 0.42f, COL_TEXT_DIM, C2D_AlignLeft);
	float lw = ui_text_width(label, 0.42f);
	ui_text_fit(value, BOT_W - 14, y, 0.42f, COL_TEXT, C2D_AlignRight, BOT_W - 28 - lw - 12);
}

void ui_bar_color(float x, float y, float w, int done, int total, u32 color)
{
	ui_round_rect(x, y, w, 4, 2, COL_BUTTON_LINE);
	if (done > 0 && total > 0) ui_round_rect(x, y, w * (done < total ? done : total) / total, 4, 2, color);
}

void ui_bar(float x, float y, float w, int done, int total)
{
	ui_bar_color(x, y, w, done, total, COL_GOT);
}

// ---- the points coin (tools: the canvas's E5 board has it at 8x) ----

static const char *coin_rows[COIN_H] = {
	"....KKKK....",
	"..KKWWYYKK..",
	".KWWYYYYGDK.",
	".KWYYWWYGDK.",
	"KWYYYWSYGGDK",
	"KWYYYWSYGGDK",
	"KWYYYWSYGGDK",
	"KWYYYWSYGGDK",
	"KWYYYWSYGGDK",
	"KWYYYWSYGGDK",
	"KYYYYWSYGGDK",
	"KYYYYSSYGGDK",
	".KYYYYYYGDK.",
	".KGYYYYGGDK.",
	"..KKGGDDKK..",
	"....KKKK....",
};

static u32 coin_color(char c)
{
	switch (c) {
	case 'K': return C2D_Color32(58, 38, 6, 255);     // outline
	case 'W': return C2D_Color32(255, 246, 208, 255); // shine
	case 'Y': return C2D_Color32(255, 214, 64, 255);  // gold
	case 'G': return C2D_Color32(236, 170, 32, 255);  // deeper gold
	case 'D': return C2D_Color32(176, 110, 14, 255);  // shade
	case 'S': return C2D_Color32(138, 84, 8, 255);    // the slot's dark side
	default: return 0;
	}
}

void ui_coin(float x, float y, float px)
{
	for (int r = 0; r < COIN_H; r++) {
		const char *row = coin_rows[r];
		for (int c = 0; c < COIN_W;) { // a run of one colour: one rectangle
			int e = c;
			while (e < COIN_W && row[e] == row[c]) e++;
			if (row[c] != '.') C2D_DrawRectSolid(x + c * px, y + r * px, 0.5f, (e - c) * px, px, coin_color(row[c]));
			c = e;
		}
	}
}

float ui_points_right(float x_right, float y, const char *text, float size, u32 color)
{
	float tw = ui_text_width(text, size), px = size < 0.55f ? 1 : 1.5f; // whole pixels by the text: crisp
	float cw = COIN_W * px;
	ui_text(text, x_right, y, size, color, C2D_AlignRight);
	ui_coin(x_right - tw - 4 - cw, y + size * 15 - COIN_H * px / 2 + 1, px);
	return x_right - tw - 4 - cw;
}

void ui_number(char *out, size_t size, int n)
{
	char tmp[16];
	snprintf(tmp, sizeof(tmp), "%d", n < 0 ? -n : n);
	size_t len = strlen(tmp), o = 0;
	if (n < 0 && o + 1 < size) out[o++] = '-';
	for (size_t i = 0; i < len && o + 1 < size; i++) {
		if (i && (len - i) % 3 == 0 && o + 1 < size) out[o++] = ',';
		out[o++] = tmp[i];
	}
	out[o] = 0;
}

void ui_button(float x, float y, float w, float h, const char *label, bool primary, bool enabled)
{
	if (primary) {
		ui_round_rect(x, y, w, h, 8, enabled ? COL_ACCENT : COL_BUTTON_LINE);
	} else {
		ui_round_rect(x, y, w, h, 8, COL_BUTTON_LINE);
		ui_round_rect(x + 1, y + 1, w - 2, h - 2, 7, COL_BUTTON);
	}
	u32 ink = primary ? COL_ACCENT_INK : COL_TEXT_SOFT;
	if (!enabled) ink = COL_TEXT_FAINT;
	float size = primary ? 0.6f : 0.5f;
	ui_text(label, x + w / 2, y + h / 2 - size * 15, size, ink, C2D_AlignCenter);
}
