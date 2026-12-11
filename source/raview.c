#include "raview.h"
#include "library.h"
#include "menu.h"
#include "pop.h"
#include "ra.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ROWS 7
#define ROW_Y 30.0f
#define ROW_H 30.0f
#define BADGE_S 26.0f
#define TEXT_X 46.0f
#define TEXT_W 286.0f   // to the points column

// Touchscreen
#define CARD_Y 26
#define CARD_H 152

// SAROO's game screen's pages and sorts (devdocs/achievements.md)
enum { PAGE_ALL, PAGE_UNLOCKED, PAGE_LOCKED, PAGE_PROGRESSION, PAGE_WIN, PAGE_MISSABLE, PAGES };
static const char *page_names[PAGES] = {"ALL ACHIEVEMENTS", "UNLOCKED", "LOCKED", "PROGRESSION", "WIN CONDITIONS", "MISSABLE"};
enum { SORT_SET, SORT_UNLOCKED, SORT_POINTS, SORT_RECENT, SORTS };
static const char *sort_names[SORTS] = {"Set order", "Unlocked first", "Points, high first", "Most recent"};
static int sort;

static Game *game;
static bool owned;      // we opened the set (not the box view, which stays under us)
static int page;
static int *list, count; // the page's achievements (indices into ra_ach), in the set's order
static int sel, first;

static bool on_page(const RaAch *a)
{
	switch (page) {
	case PAGE_UNLOCKED: return a->when != 0;
	case PAGE_LOCKED: return a->when == 0;
	case PAGE_PROGRESSION: return a->type == RA_PROGRESSION;
	case PAGE_WIN: return a->type == RA_WIN;
	case PAGE_MISSABLE: return a->type == RA_MISSABLE;
	default: return true;
	}
}

static int cmp(const void *pa, const void *pb)
{
	int i = *(const int *)pa, j = *(const int *)pb;
	const RaAch *a = ra_ach(i), *b = ra_ach(j);
	long d = 0;
	if (sort == SORT_UNLOCKED) d = (long)(b->when != 0) - (long)(a->when != 0);
	else if (sort == SORT_POINTS) d = (long)b->points - (long)a->points;
	else if (sort == SORT_RECENT) d = (long)b->when - (long)a->when; // locked: 0, last
	if (d) return d < 0 ? -1 : 1;
	return i - j; // ties in the set's order
}

// The page's list; the highlight stays on the same achievement when it's on the new page.
static void build(int keep)
{
	count = 0;
	sel = 0;
	for (int i = 0; i < ra_count(); i++)
		if (on_page(ra_ach(i))) list[count++] = i;
	if (sort) qsort(list, count, sizeof(int), cmp);
	for (int k = 0; k < count; k++)
		if (list[k] == keep) sel = k;
	first = sel - ROWS / 2;
	if (first > count - ROWS) first = count - ROWS;
	if (first < 0) first = 0;
}

bool raview_enter(Game *g)
{
	if (!g || g->plat == PLAT_3DS || !g->ra) return false;
	owned = !ra_is_open(g);
	if (owned && !ra_open(g)) {
		ra_close();
		owned = false;
		return false;
	}
	list = malloc(sizeof(int) * (ra_count() ? ra_count() : 1));
	if (!list) {
		if (owned) ra_close();
		return false;
	}
	game = g;
	page = PAGE_ALL;
	sort = lib_get("ach.sort", 0) % SORTS;
	build(-1);
	return true;
}

static void resort(void)
{
	lib_set("ach.sort", sort);
	build(count ? list[sel] : -1);
}

void raview_open_sort(void)
{
	PopRow row = {"Sorting", sort_names, SORTS, &sort};
	pop_open("SORT  \xC2\xB7  ACHIEVEMENTS", &row, 1, resort);
}

void raview_leave(void)
{
	free(list);
	list = NULL;
	count = 0;
	if (owned) ra_close();
	owned = false;
	game = NULL;
}

static const Chip chips[] = {
	{"A", "Play", KEY_A, true},
	{"\xE2\x86\x91\xE2\x86\x93", "Move", 0, false},
	{"L/R", "Page", KEY_R, false},
	{"SELECT", "Sort", KEY_SELECT, false},
	{"B", "Back", KEY_B, false},
};

static void move(int to)
{
	if (!count) return;
	sel = to;
	if (sel < first) first = sel;
	if (sel >= first + ROWS) first = sel - ROWS + 1;
}

CarouselAction raview_update(u32 down, u32 repeat, const touchPosition *touch)
{
	down |= ui_chips_touch(chips, 5, down, touch);
	if (down & KEY_SELECT) return ACT_SORT;
	if (down & KEY_B) return ACT_BACK;
	if (down & KEY_A) return ACT_PLAY;
	if (down & KEY_START) {
		MenuItem items[3] = {
			{"Play", "A", ACT_PLAY, true},
			{"Sort", "SELECT", ACT_SORT, true},
			{"Back", "B", ACT_BACK, true},
		};
		menu_open("OPTIONS  \xC2\xB7  ACHIEVEMENTS", items, 3);
		return ACT_NONE;
	}
	if (down & (KEY_L | KEY_R)) {
		int keep = count ? list[sel] : -1;
		page = (page + (down & KEY_R ? 1 : PAGES - 1)) % PAGES;
		build(keep);
	}
	if (count) {
		// Up/Down one at a time (wrapping, as SAROO's lists), Left/Right a screenful.
		if (repeat & (KEY_UP | KEY_CPAD_UP)) move((sel + count - 1) % count);
		if (repeat & (KEY_DOWN | KEY_CPAD_DOWN)) move((sel + 1) % count);
		if (repeat & (KEY_LEFT | KEY_CPAD_LEFT)) move(sel >= ROWS ? sel - ROWS : 0);
		if (repeat & (KEY_RIGHT | KEY_CPAD_RIGHT)) move(sel + ROWS < count ? sel + ROWS : count - 1);
	}
	return ACT_NONE;
}

static const char *skip_short(const RaAch *a)
{
	return a->skip == 1 ? (game && game->plat == PLAT_GBA ? "can't be checked" : "not on the DS") : a->skip == 2 ? "no room" : "not checked";
}

void raview_draw_top(void)
{
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, TOP_H, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_IN, COL_BG_TOP_IN);
	if (!game) return;

	// The header: the page, the count, the completion bar under them.
	char head[48];
	snprintf(head, sizeof(head), "%s   L / R", page_names[page]);
	ui_text(head, 12, 6, 0.45f, COL_TEXT_DIM, C2D_AlignLeft);
	if (sort) ui_text(sort_names[sort], 12 + ui_text_width(head, 0.45f) + 12, 7, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft);
	int n = ra_count(), got = ra_unlocked();
	char right[32];
	snprintf(right, sizeof(right), "%d / %d", got, n);
	// mastered: the count and "MASTERED" in gold; beaten: silver
	u32 col = game->mastered ? COL_GOLD : game->beaten ? COL_SILVER : COL_TEXT_DIM;
	ui_text(right, TOP_W - 12, 6, 0.45f, col, C2D_AlignRight);
	if (game->mastered || game->beaten)
		ui_text(game->mastered ? "MASTERED" : "BEATEN", TOP_W - 22 - ui_text_width(right, 0.45f), 7, 0.36f, col, C2D_AlignRight);
	ui_round_rect(12, 22, TOP_W - 24, 3, 1.5f, COL_BUTTON_LINE);
	if (got && n) ui_round_rect(12, 22, (TOP_W - 24) * got / n, 3, 1.5f, COL_GOT);

	if (!count) {
		ui_text(page == PAGE_UNLOCKED ? "Nothing unlocked yet" : page == PAGE_LOCKED ? "Everything's unlocked"
		        : "None of this kind", TOP_W / 2, 110, 0.55f, COL_TEXT_DIM, C2D_AlignCenter);
		return;
	}
	for (int r = 0; r < ROWS && first + r < count; r++) {
		int i = list[first + r];
		const RaAch *a = ra_ach(i);
		float y = ROW_Y + r * ROW_H;
		bool got_it = a->when != 0;
		if (first + r == sel) ui_round_rect(6, y, TOP_W - 18, ROW_H - 1, 6, COL_BUTTON_LINE);
		const C2D_Image *b = ra_badge(i, !got_it);
		if (b) C2D_DrawImageAt(*b, 12, y + 2, 0.5f, NULL, BADGE_S / 32, BADGE_S / 32);
		else ui_rect(12, y + 2, BADGE_S, BADGE_S, COL_BUTTON);
		u32 title = got_it ? COL_GOT : a->skip ? COL_TEXT_FAINT : COL_TEXT_SOFT;
		ui_text_fit(a->title, TEXT_X, y + 2, 0.46f, title, C2D_AlignLeft, TEXT_W);
		ui_text_fit(a->desc, TEXT_X, y + 16, 0.36f, COL_TEXT_FAINT, C2D_AlignLeft, TEXT_W);
		char pts[16];
		snprintf(pts, sizeof(pts), "%u", a->points);
		ui_text(pts, TOP_W - 18, y + 2, 0.42f, COL_TEXT_DIM, C2D_AlignRight);
		char when[24] = "";
		if (got_it) {
			time_t t = a->when;
			strftime(when, sizeof(when), "%d %b", localtime(&t));
		} else if (a->skip) {
			snprintf(when, sizeof(when), "%s", skip_short(a));
		}
		if (*when) ui_text(when, TOP_W - 18, y + 16, 0.34f, got_it ? COL_GOT : COL_TEXT_FAINT, C2D_AlignRight);
	}
	// where the screen is in the list
	if (count > ROWS) {
		float h = ROWS * ROW_H - 4, th = h * ROWS / count, ty = ROW_Y + 2 + (h - th) * first / (count - ROWS);
		ui_round_rect(TOP_W - 7, ROW_Y + 2, 2, h, 1, COL_BUTTON_LINE);
		ui_round_rect(TOP_W - 7, ty, 2, th, 1, COL_ACCENT);
	}
}

void raview_draw_bottom(const char *status)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	if (!game) return;
	ui_text_fit(game->name, 14, 8, 0.4f, COL_TEXT_DIM, C2D_AlignLeft, 190);
	char pts[40];
	char pa[16], pb[16];
	ui_number(pa, sizeof(pa), ra_points_got());
	ui_number(pb, sizeof(pb), ra_points());
	snprintf(pts, sizeof(pts), "%s / %s", pa, pb);
	ui_points_right(BOT_W - 14, 8, pts, 0.4f, game->mastered ? COL_GOLD : COL_TEXT_DIM);

	// The highlighted achievement in full: badge, title (2 lines), type and points, the
	// description (4 lines), when it was unlocked.
	ui_round_rect(14, CARD_Y, 292, CARD_H, 10, COL_BUTTON);
	const RaAch *a = count ? ra_ach(list[sel]) : NULL;
	if (a) {
		static const Game *done_game;
		static u32 done_id;
		static char tl[2][UI_WRAP_LEN], dl[4][UI_WRAP_LEN];
		static int ntl, ndl;
		if (game != done_game || a->id != done_id) { // measured only when it changes
			done_game = game;
			done_id = a->id;
			ntl = ui_wrap(a->title, 0.5f, 208, tl, 2);
			ndl = ui_wrap(a->desc, 0.42f, 272, dl, 4);
		}
		const C2D_Image *b = ra_badge(list[sel], !a->when);
		if (b) C2D_DrawImageAt(*b, 24, CARD_Y + 10, 0.5f, NULL, 1.5f, 1.5f);
		else ui_rect(24, CARD_Y + 10, 48, 48, COL_BUTTON_LINE);
		for (int i = 0; i < ntl; i++)
			ui_text_fit(tl[i], 82, CARD_Y + 10 + i * 16, 0.5f, a->when ? COL_GOT : COL_TEXT, C2D_AlignLeft, 208);
		static const char *types[] = {"", "Progression", "Win condition", "Missable"};
		char meta[48];
		snprintf(meta, sizeof(meta), "%u points%s%s", a->points, a->type ? "  \xC2\xB7  " : "", types[a->type < 4 ? a->type : 0]);
		ui_text(meta, 82, CARD_Y + 12 + ntl * 16, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft);
		for (int i = 0; i < ndl; i++)
			ui_text_fit(dl[i], 24, CARD_Y + 64 + i * 14, 0.42f, COL_TEXT_SOFT, C2D_AlignLeft, 272);
		char info[64] = "Locked";
		if (a->when) {
			time_t t = a->when;
			strftime(info, sizeof(info), "Unlocked %d %b %Y, %H:%M", localtime(&t));
		} else if (a->skip == 1) {
			snprintf(info, sizeof(info), game->plat == PLAT_GBA ? "Not checked: it reads past the GBA's memory map"
			                                                    : "Not checked on the DS: it reads the ARM9's own memory");
		} else if (a->skip) {
			snprintf(info, sizeof(info), "Not checked%s: %s", game->plat == PLAT_GBA ? "" : " on the DS",
			         a->skip == 2 ? "no room for it" : "it didn't parse");
		}
		ui_text_fit(info, 24, CARD_Y + CARD_H - 17, 0.38f, a->when ? COL_GOT : COL_TEXT_FAINT, C2D_AlignLeft, 272);
	}

	if (status && *status) ui_text_fit(status, BOT_W / 2, CARD_Y + CARD_H - 30, 0.4f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	ui_chips(chips, 5);
}
