#include "grid.h"
#include "art.h"
#include "library.h"
#include "menu.h"
#include "ui.h"
#include <ctype.h>
#include <time.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define COLS 7
#define CELL_W 54.0f
#define CELL_H 62.0f
#define GRID_X 11.0f   // left edge of the first column
#define GRID_Y 28.0f   // top of the first row when scrolled to the top
#define BOX_MAX_W 46.0f
#define BOX_MAX_H 52.0f
#define BOX_FOOT 57.0f // a box stands this far below its cell's top
#define HEAD_H 24.0f


static float top, top_to; // first row shown (eased), and where it's going
static int rest;          // frames since the highlight last moved

static int rows(void) { return (carousel_count() + COLS - 1) / COLS; }

// Keep the highlight on the 2nd or 3rd row on screen (the 1st at the very top).
static void follow(bool jump)
{
	int row = carousel_sel() / COLS;
	if (row < top_to + 1) top_to = row > 0 ? row - 1 : 0;
	if (row > top_to + 2) top_to = row - 2;
	float max = rows() - 3;
	if (top_to > max) top_to = max;
	if (top_to < 0) top_to = 0;
	if (jump) top = top_to;
	rest = 0;
}

void grid_enter(void)
{
	top_to = 1e9f; // recomputed from the chosen game
	follow(true);
	top_to = top = floorf(top);
}

static const Chip grid_chips[] = {
	{"A", "Open box", KEY_A, true},
	{"X", "Play", KEY_X, false},   // A opens the box, X starts the game at once (the user, 2026-11-29)
	{"Y", "Carousel", KEY_Y, false},
	{"L/R", "Page", KEY_R, false},
	{"SELECT", "Sort & Filter", KEY_SELECT, false},
	{"START", "Options", KEY_START, false},
};

CarouselAction grid_update(u32 down, u32 repeat, const touchPosition *touch)
{
	down |= ui_chips_touch(grid_chips, 6, down, touch);
	if (down & (KEY_Y | KEY_B)) return ACT_BACK;
	if (down & KEY_SELECT) return ACT_SORT;
	if (down & KEY_START) {
		game_options(true);
		return ACT_NONE;
	}
	if (down & (KEY_L | KEY_R)) {
		carousel_page(down & KEY_R ? 1 : -1);
		follow(true);
	}
	int n = carousel_count(), sel = carousel_sel(), to = sel;
	if (n) {
		if (repeat & (KEY_LEFT | KEY_CPAD_LEFT)) to = sel > 0 ? sel - 1 : n - 1;
		if (repeat & (KEY_RIGHT | KEY_CPAD_RIGHT)) to = sel < n - 1 ? sel + 1 : 0;
		if ((repeat & (KEY_UP | KEY_CPAD_UP)) && sel >= COLS) to = sel - COLS;
		if (repeat & (KEY_DOWN | KEY_CPAD_DOWN)) {
			if (sel + COLS < n) to = sel + COLS;
			else if (sel / COLS < (n - 1) / COLS) to = n - 1; // the last row is short
		}
		if (to != sel) {
			carousel_set_sel(to);
			follow(false);
		}
		if (down & KEY_A) return ACT_BOX;
		if (down & KEY_X) return ACT_PLAY;
	}

	// the list changed under us (a page, Sort & Filter, a favourite): the highlight back in sight
	int row = carousel_sel() / COLS, max = rows() - 3;
	if (row < top_to || row > top_to + 2 || top_to > (max > 0 ? max : 0)) follow(false);
	top += (top_to - top) / 3; // a third of the way each frame, as SAROO's grid
	if (fabsf(top_to - top) < 0.002f) top = top_to;
	rest++;
	return ACT_NONE;
}

// The box's size in a cell, standing on the cell's floor.
static void box_size(const Game *g, const C2D_Image *img, float *w, float *h)
{
	float a = cover_aspect(g, img);
	if (a >= BOX_MAX_W / BOX_MAX_H) {
		*w = BOX_MAX_W;
		*h = BOX_MAX_W / a;
	} else {
		*h = BOX_MAX_H;
		*w = BOX_MAX_H * a;
	}
}

void grid_draw_top(void)
{
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, TOP_H, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_IN, COL_BG_TOP_IN);
	int n = carousel_count(), sel = carousel_sel();

	if (n) {
		// Covers to load: the ones in sight (and a row either side), nearest the highlight first.
		int first = (int)floorf(top) - 1, last = (int)floorf(top) + 4;
		if (first < 0) first = 0;
		int want[COLS * 6], dist[COLS * 6], nw = 0;
		int sr = sel / COLS, sc = sel % COLS;
		for (int r = first; r <= last; r++)
			for (int c = 0; c < COLS; c++) {
				int vi = r * COLS + c;
				if (vi >= n || nw == COLS * 6) continue;
				int d = abs(r - sr) * 3 + abs(c - sc) * 2, k = nw++;
				while (k > 0 && dist[k - 1] > d) { // insertion sort by distance
					want[k] = want[k - 1];
					dist[k] = dist[k - 1];
					k--;
				}
				want[k] = vi;
				dist[k] = d;
			}
		for (int k = 0; k < nw; k++) art_want(carousel_game(want[k]), carousel_index(want[k]));

		for (int r = first; r <= last; r++) {
			float cy = GRID_Y + (r - top) * CELL_H;
			if (cy > TOP_H || cy + CELL_H < HEAD_H) continue;
			for (int c = 0; c < COLS; c++) {
				int vi = r * COLS + c;
				if (vi >= n || vi == sel) continue;
				Game *g = carousel_game(vi);
				const C2D_Image *img = art_front(g, carousel_index(vi));
				float w, h;
				box_size(g, img, &w, &h);
				float x = GRID_X + c * CELL_W + (CELL_W - w) / 2, y = cy + BOX_FOOT - h;
				ui_rect(x + 2, y + 3, w, h, C2D_Color32(0, 0, 0, 90));
				cover_draw(g, carousel_index(vi), img, x, y, w, h, 1.0f);
				award_frame(g, x, y, w, h, 0.6f, 1.0f); // mastered gold, beaten silver
			}
		}
		// The highlighted box last, over its neighbours: 112%, lifted, framed in the accent.
		int r = sel / COLS, c = sel % COLS;
		Game *g = carousel_game(sel);
		const C2D_Image *img = art_front(g, carousel_index(sel));
		float w, h;
		box_size(g, img, &w, &h);
		w *= 1.12f;
		h *= 1.12f;
		float x = GRID_X + c * CELL_W + (CELL_W - w) / 2;
		float y = GRID_Y + (r - top) * CELL_H + BOX_FOOT - 3 - h;
		ui_rect(x + 3, y + 5, w, h, C2D_Color32(0, 0, 0, 140));
		ui_rect(x - 2, y - 2, w + 4, h + 4, COL_ACCENT);
		cover_draw(g, carousel_index(sel), img, x, y, w, h, 1.0f);
	} else {
		ui_text("No games here", TOP_W / 2, 100, 0.7f, COL_TEXT, C2D_AlignCenter);
		ui_text("L / R: another page.  START: Sort & Filter.", TOP_W / 2, 130, 0.45f, COL_TEXT_DIM, C2D_AlignCenter);
	}

	// The header over the rows scrolling under it.
	ui_rect(0, 0, TOP_W, HEAD_H - 4, COL_BG_TOP_OUT);
	C2D_DrawRectangle(0, HEAD_H - 4, 0.5f, TOP_W, 6, COL_BG_TOP_OUT, COL_BG_TOP_OUT, 0, 0);
	// "DS  ·  ALL GAMES   L / R", then the sort and filters in use, fainter
	char head[160], page[32], tags[96];
	size_t pn = 0;
	for (const char *p = carousel_page_name(); *p && pn < sizeof(page) - 1; p++) page[pn++] = toupper((u8)*p);
	page[pn] = 0;
	carousel_tags(tags, sizeof(tags));
	snprintf(head, sizeof(head), "%s  \xC2\xB7  %s   L / R", plat_name(carousel_platform()), page);
	ui_text(head, 12, 6, 0.45f, COL_TEXT_DIM, C2D_AlignLeft);
	if (tags[0]) ui_text_fit(tags, 12 + ui_text_width(head, 0.45f) + 12, 7, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft, 300 - ui_text_width(head, 0.45f));
	char count[24];
	snprintf(count, sizeof(count), "%d / %d", n ? sel + 1 : 0, n);
	ui_text(count, TOP_W - 12, 6, 0.45f, COL_TEXT_DIM, C2D_AlignRight);
}


void grid_draw_bottom(const char *status)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	int n = carousel_count();
	if (n) {
		int sel = carousel_sel();
		Game *g = carousel_game(sel);
		if (rest > 10) games_read_code(g); // once the highlight rests
		game_info_draw(g, carousel_index(sel), true);
	}
	if (status && *status) ui_text_fit(status, BOT_W / 2, 166, 0.4f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	ui_chips(grid_chips, 6);
}