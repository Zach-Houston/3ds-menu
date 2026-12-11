#include "carousel.h"
#include "art.h"
#include "library.h"
#include "menu.h"
#include "pop.h"
#include "ui.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define VISIBLE 3          // boxes drawn either side of the chosen one
#define BASE_Y 172.0f      // where the boxes stand
#define BOX_H 124.0f       // the chosen box's height


// ---- pages, sort and filters (SAROO's grid: devdocs/README.md "Pages, sort and filter") ----

enum { PG_ALL, PG_RECENT, PG_NEW, PG_FAV, PG_SETS, PG_PROGRESS, PG_MASTERED, PG_COUNT };
static const char *page_names[PG_COUNT] = {"All Games", "Recently Played", "New", "Favourites",
                                           "With Achievements", "In Progress", "Mastered"};
// (achievements last: the 3DS has the ones before it)
enum { SO_NAME, SO_RECENT, SO_MOST, SO_REGION, SO_RATING, SO_YEAR, SO_ACH, SO_COUNT };
static const char *sort_names[SO_COUNT] = {"Name A-Z", "Recently played", "Most played", "Region", "Rating",
                                           "Release year", "Achievements"};
static const char *region_names[REG_COUNT] = {"Any", "USA", "Europe", "Japan", "Other"};
static const char *lang_names[LANG_COUNT] = {"Any", "English", "Japanese"};

// The Genre filter's values for each system: "Any", then the genres (gameinfo.txt, library.h) of
// three or more of its games, the biggest first (as SAROO's: GENRE_MIN).
#define GENRE_MIN 3
#define GENRE_VALUES 33
static const char *genre_vals[PLAT_COUNT][GENRE_VALUES];
static int genre_ids[PLAT_COUNT][GENRE_VALUES], genre_n[PLAT_COUNT];

typedef struct { int page, sort, genre, region, lang; } Settings;
static Settings set[PLAT_COUNT];
static int last[PLAT_COUNT];   // each system's chosen game (index in the full list), -1: none yet

static GameList *all;
static int plat = PLAT_DS;
static int *view;          // indices into all->g: the system's games on this page, filtered and sorted
static int view_count;
static int sel;            // index into view
static float pos;          // animated scroll position (follows sel)

static int pages_for(int p) { return p != PLAT_3DS ? PG_COUNT : PG_FAV + 1; }   // achievements: DS and GBA
static int sorts_for(int p) { return p != PLAT_3DS ? SO_COUNT : SO_ACH; }

static bool on_page(const Game *g, int page)
{
	switch (page) {
	case PG_RECENT: return g->plays > 0;
	case PG_NEW: return g->plays == 0;
	case PG_FAV: return g->fav;
	case PG_SETS: return g->ra;
	case PG_PROGRESS: return g->ra && g->ach_got && (!g->ach_total || g->ach_got < g->ach_total);
	case PG_MASTERED: return g->ra && g->ach_total && g->ach_got >= g->ach_total;
	default: return true;
	}
}

static int sort_by;
static int ach_key(const Game *g) // per mille unlocked; no set: below any set
{
	if (!g->ra) return -1;
	return g->ach_total ? g->ach_got * 1000 / g->ach_total : 0;
}

static int cmp_view(const void *pa, const void *pb)
{
	int a = *(const int *)pa, b = *(const int *)pb;
	const Game *x = &all->g[a], *y = &all->g[b];
	long d = 0;
	switch (sort_by) {
	case SO_RECENT: d = (long)y->last_played - (long)x->last_played; break; // never played: 0, last
	case SO_MOST: d = (long)y->plays - (long)x->plays; break;
	case SO_REGION: d = (long)x->region - (long)y->region; break;
	case SO_RATING: d = (long)y->rating - (long)x->rating; break;          // best first; unrated last
	case SO_YEAR: d = (long)(x->year ? x->year : 9999) - (long)(y->year ? y->year : 9999); break; // oldest first
	case SO_ACH: d = (long)ach_key(y) - (long)ach_key(x); break;
	}
	if (d) return d < 0 ? -1 : 1;
	return a - b; // ties by name: the full list is in name order
}

static void build_view(int keep)
{
	const Settings *s = &set[plat];
	view_count = 0;
	for (int i = 0; i < all->count; i++) {
		const Game *g = &all->g[i];
		if (g->plat != plat || !on_page(g, s->page)) continue;
		if (s->region && g->region != s->region) continue;
		if (s->lang && !(g->lang & (1 << s->lang))) continue;
		if (s->genre && !(g->genres & (1u << genre_ids[plat][s->genre]))) continue;
		view[view_count++] = i;
	}
	sort_by = s->page == PG_RECENT ? SO_RECENT : s->sort; // Recently Played is in its own order
	if (sort_by != SO_NAME) qsort(view, view_count, sizeof(int), cmp_view);
	sel = 0;
	for (int i = 0; i < view_count; i++)
		if (view[i] == keep) sel = i;
	pos = sel;
}

// Each system's Genre values: its games' genres with GENRE_MIN or more games, the biggest first.
static void build_genres(void)
{
	for (int p = 0; p < PLAT_COUNT; p++) {
		int count[32] = {0}, n = lib_genre_count();
		for (int i = 0; i < all->count; i++)
			if (all->g[i].plat == p)
				for (int k = 0; k < n && k < 32; k++) count[k] += (all->g[i].genres >> k) & 1;
		genre_vals[p][0] = "Any";
		genre_ids[p][0] = -1;
		genre_n[p] = 1;
		while (genre_n[p] < GENRE_VALUES) {
			int best = -1;
			for (int k = 0; k < n && k < 32; k++)
				if (count[k] >= GENRE_MIN && (best < 0 || count[k] > count[best])) best = k;
			if (best < 0) break;
			genre_vals[p][genre_n[p]] = lib_genre(best);
			genre_ids[p][genre_n[p]++] = best;
			count[best] = 0;
		}
	}
}

void carousel_init(GameList *games)
{
	all = games;
	view = malloc(sizeof(int) * (games->count ? games->count : 1));
	view_count = 0;
	for (int p = 0; p < PLAT_COUNT; p++) last[p] = -1;
	build_genres();
	build_view(-1);
}

void carousel_exit(void)
{
	free(view);
	view = NULL;
}

Game *carousel_selected(void)
{
	return view_count ? &all->g[view[sel]] : NULL;
}

int carousel_count(void) { return view_count; }
Game *carousel_game(int vi) { return &all->g[view[vi]]; }
int carousel_index(int vi) { return view[vi]; }
int carousel_sel(void) { return sel; }

void carousel_set_sel(int vi)
{
	if (vi >= 0 && vi < view_count) sel = vi;
	pos = sel;
}

void carousel_set_platform(int p)
{
	if (p < 0 || p >= PLAT_COUNT) return;
	if (view_count) last[plat] = view[sel];
	plat = p;
	build_view(last[plat]);
}

int carousel_platform(void) { return plat; }

int carousel_platform_count(int p)
{
	int n = 0;
	for (int i = 0; i < all->count; i++) n += all->g[i].plat == p;
	return n;
}

void carousel_refilter(void)
{
	build_view(view_count ? view[sel] : last[plat]);
}

void carousel_show_game(const Game *g)
{
	int i = g ? (int)(g - all->g) : -1;
	if (i < 0 || i >= all->count) {
		carousel_refilter();
		return;
	}
	last[g->plat] = i;
	if (g->plat == plat) build_view(i); // another system's list stands on it when it's next shown
}

void carousel_page(int dir)
{
	int n = pages_for(plat);
	set[plat].page = (set[plat].page + dir + n) % n;
	carousel_refilter();
}

const char *carousel_page_name(void) { return page_names[set[plat].page]; }

void carousel_tags(char *out, size_t size)
{
	const Settings *s = &set[plat];
	const char *parts[4];
	int n = 0;
	if (s->genre) parts[n++] = genre_vals[plat][s->genre];
	if (s->region) parts[n++] = region_names[s->region];
	if (s->lang) parts[n++] = lang_names[s->lang];
	if (s->sort && s->page != PG_RECENT) parts[n++] = sort_names[s->sort];
	out[0] = 0;
	for (int i = 0; i < n; i++)
		snprintf(out + strlen(out), size - strlen(out), "%s%s", i ? "  \xC2\xB7  " : "", parts[i]);
}

void carousel_open_sort(void)
{
	static char title[48];
	snprintf(title, sizeof(title), "SORT & FILTER  \xC2\xB7  %s", plat_name(plat));
	if (set[plat].sort >= sorts_for(plat)) set[plat].sort = 0;
	if (set[plat].genre >= genre_n[plat]) set[plat].genre = 0;
	PopRow rows[4] = {
		{"Sorting", sort_names, sorts_for(plat), &set[plat].sort},
		{"Genre", genre_vals[plat], genre_n[plat], &set[plat].genre},
		{"Region", region_names, REG_COUNT, &set[plat].region},
		{"Language", lang_names, LANG_COUNT, &set[plat].lang},
	};
	// (a system without genres, the 3DS for now: no Genre row)
	if (genre_n[plat] > 1) pop_open(title, rows, 4, carousel_refilter);
	else {
		rows[1] = rows[2];
		rows[2] = rows[3];
		pop_open(title, rows, 3, carousel_refilter);
	}
}

static const char *plat_key(int p) { return p == PLAT_3DS ? "3ds" : p == PLAT_GBA ? "gba" : "ds"; }

void carousel_save(void)
{
	if (view_count) last[plat] = view[sel];
	lib_set("platform", plat);
	for (int p = 0; p < PLAT_COUNT; p++) {
		char k[24], key[180];
		snprintf(k, sizeof(k), "%s.page", plat_key(p)); lib_set(k, set[p].page);
		snprintf(k, sizeof(k), "%s.sort", plat_key(p)); lib_set(k, set[p].sort);
		snprintf(k, sizeof(k), "%s.region", plat_key(p)); lib_set(k, set[p].region);
		snprintf(k, sizeof(k), "%s.lang", plat_key(p)); lib_set(k, set[p].lang);
		// the genre by name: the list's order changes with the games on the card
		snprintf(k, sizeof(k), "%s.genre", plat_key(p)); lib_set_str(k, set[p].genre ? genre_vals[p][set[p].genre] : "");
		snprintf(k, sizeof(k), "%s.game", plat_key(p));
		if (last[p] >= 0) {
			lib_key(&all->g[last[p]], key, sizeof(key));
			lib_set_str(k, key);
		}
	}
}

void carousel_load(void)
{
	for (int p = 0; p < PLAT_COUNT; p++) {
		char k[24];
		snprintf(k, sizeof(k), "%s.page", plat_key(p)); set[p].page = lib_get(k, 0) % pages_for(p);
		snprintf(k, sizeof(k), "%s.sort", plat_key(p)); set[p].sort = lib_get(k, 0) % sorts_for(p);
		snprintf(k, sizeof(k), "%s.region", plat_key(p)); set[p].region = lib_get(k, 0) % REG_COUNT;
		snprintf(k, sizeof(k), "%s.lang", plat_key(p)); set[p].lang = lib_get(k, 0) % LANG_COUNT;
		snprintf(k, sizeof(k), "%s.genre", plat_key(p));
		const char *genre = lib_get_str(k);
		set[p].genre = 0;
		for (int i = 1; i < genre_n[p]; i++)
			if (!strcmp(genre_vals[p][i], genre)) set[p].genre = i;
		snprintf(k, sizeof(k), "%s.game", plat_key(p));
		Game *g = lib_find(lib_get_str(k));
		last[p] = g ? (int)(g - all->g) : -1;
	}
	plat = lib_get("platform", PLAT_DS) % PLAT_COUNT;
	build_view(last[plat]);
}

static const Chip carousel_chips[] = {
	{"A", "Open box", KEY_A, true},
	{"X", "Play", KEY_X, false},   // A opens the box, X starts the game at once (the user, 2026-11-29)
	{"Y", "Grid", KEY_Y, false},
	{"L/R", "Page", KEY_R, false},
	{"SELECT", "Sort & Filter", KEY_SELECT, false},
	{"START", "Options", KEY_START, false},
};

const char *region_label(int r) { return r > 0 && r < REG_COUNT ? region_names[r] : ""; }

void game_options(bool in_grid)
{
	Game *g = carousel_selected();
	if (!g) return;
	char title[128];
	snprintf(title, sizeof(title), "OPTIONS  \xC2\xB7  %s", g->name);
	MenuItem items[8] = {
		{"Open the box", "A", ACT_BOX, true},
		{"Play", "X", ACT_PLAY, true},
		{"Read the manual", NULL, ACT_MANUAL, g->manual},
		{"Achievements", NULL, ACT_ACHIEVEMENTS, g->ra},
		{g->fav ? "Remove from favourites" : "Add to favourites", NULL, ACT_FAV, true},
		{in_grid ? "Carousel" : "Grid view", "Y", in_grid ? ACT_BACK : ACT_GRID, true},
		{"Sort & Filter", "SELECT", ACT_SORT, true},
		{"Home", in_grid ? NULL : "B", ACT_HOME, true},
	};
	menu_open(title, items, 8);
}

CarouselAction carousel_update(u32 down, u32 repeat, const touchPosition *touch)
{
	down |= ui_chips_touch(carousel_chips, 6, down, touch);
	if (down & KEY_B) return ACT_HOME;
	if (down & KEY_SELECT) return ACT_SORT;
	if (down & KEY_START) {
		game_options(false);
		return ACT_NONE;
	}
	if (down & KEY_R) carousel_page(1);
	if (down & KEY_L) carousel_page(-1);
	if (view_count) {
		int was = sel;
		if (repeat & (KEY_LEFT | KEY_CPAD_LEFT)) sel = (sel + view_count - 1) % view_count;
		if (repeat & (KEY_RIGHT | KEY_CPAD_RIGHT)) sel = (sel + 1) % view_count;
		// Round the end of a list that's drawn as a loop: the same one step as any other, from the
		// matching place on the other side (the boxes are drawn by position modulo the count).
		if (view_count >= 2 * VISIBLE + 2) {
			if (was == 0 && sel == view_count - 1) pos += view_count;
			else if (was == view_count - 1 && sel == 0) pos -= view_count;
		}
		if (down & KEY_A) return ACT_BOX;
		if (down & KEY_X) return ACT_PLAY;
	}
	if (down & KEY_Y) return ACT_GRID;
	// Ease towards the chosen box (a long way, as after a jump in a long list: straight there).
	float d = sel - pos;
	if (fabsf(d) > VISIBLE + 1 && view_count >= 2 * VISIBLE + 2) pos = sel;
	else pos += d * 0.25f;
	if (fabsf(sel - pos) < 0.002f) pos = sel;
	return ACT_NONE;
}

// ---- drawing ----

void draw_star(float cx, float cy, float r, u32 color)
{
	float px[10], py[10];
	for (int i = 0; i < 10; i++) {
		float a = -(float)M_PI / 2 + i * (float)M_PI / 5, rr = i & 1 ? r * 0.45f : r;
		px[i] = cx + cosf(a) * rr;
		py[i] = cy + sinf(a) * rr;
	}
	for (int i = 0; i < 10; i++) {
		int j = (i + 1) % 10;
		C2D_DrawTriangle(cx, cy, color, px[i], py[i], color, px[j], py[j], color, 0.5f);
	}
}

// A card in the game's colour with its name, for games without box art yet.
static void draw_placeholder(Game *g, int idx, float x, float y, float w, float h, float alpha)
{
	u8 a = (u8)(alpha * 255);
	u32 c = g->color;
	u32 top = C2D_Color32(0x60 + (c & 0x7f), 0x60 + ((c >> 8) & 0x7f), 0x60 + ((c >> 16) & 0x7f), a);
	u32 bot = C2D_Color32(0x10 + ((c >> 8) & 0x3f), 0x10 + ((c >> 16) & 0x3f), 0x20 + ((c >> 24) & 0x3f), a);
	C2D_DrawRectangle(x, y, 0.5f, w, h, top, top, bot, bot);
	if (g->plat == PLAT_GBA) {
		// a GBA box's silver GAME BOY ADVANCE band down the left, its purple corner at the top
		float bw = w * 0.15f;
		u32 s1 = C2D_Color32(0x9a, 0x9e, 0xa6, a), s2 = C2D_Color32(0xe9, 0xeb, 0xee, a);
		C2D_DrawRectangle(x, y, 0.5f, bw * 0.5f, h, s1, s2, s1, s2);
		C2D_DrawRectangle(x + bw * 0.5f, y, 0.5f, bw * 0.5f, h, s2, s1, s2, s1);
		ui_rect(x, y, bw, h * 0.09f, C2D_Color32(0x4a, 0x3a, 0x8a, a));
	} else {
		float strip = h * 0.08f;
		ui_rect(x, y, w, strip, C2D_Color32(0xf4, 0xf4, 0xf4, a));
		if (strip >= 5) ui_text(plat_name(g->plat), x + 3, y + strip * 0.1f, strip / 30.0f * 0.9f, C2D_Color32(0x22, 0x22, 0x22, a), C2D_AlignLeft);
	}
	const C2D_Image *icon = art_icon(g, idx);
	if (icon) {
		float s = w * 0.45f / 48.0f;
		C2D_ImageTint tint;
		C2D_AlphaImageTint(&tint, alpha);
		C2D_DrawImageAt(*icon, x + w / 2 - 24 * s, y + h * 0.3f, 0.5f, &tint, s, s);
	}
	if (w > 60) ui_text_fit(g->name, x + 5, y + h - 16, 0.42f, C2D_Color32(0xff, 0xff, 0xff, a), C2D_AlignLeft, w - 10);
}

float cover_aspect(const Game *g, const C2D_Image *img)
{
	if (img) return (float)img->subtex->width / img->subtex->height;
	return g->plat == PLAT_DS ? 1.12f : g->plat == PLAT_GBA ? 1.0f : 0.9f;
}

void cover_draw(Game *g, int idx, const C2D_Image *img, float x, float y, float w, float h, float alpha)
{
	if (img) {
		C2D_ImageTint tint;
		C2D_AlphaImageTint(&tint, alpha);
		C2D_DrawImageAt(*img, x, y, 0.5f, &tint, w / img->subtex->width, h / img->subtex->height);
	} else {
		draw_placeholder(g, idx, x, y, w, h, alpha);
	}
}

static void draw_box(int vi, float d)
{
	Game *g = &all->g[view[vi]];
	float ad = fabsf(d);
	float scale = 1.0f / (1.0f + 0.45f * ad);
	float spread = 96.0f * ad - 10.0f * ad * ad;
	float cx = TOP_W / 2 + (d < 0 ? -spread : spread);
	float alpha = 1.0f - 0.22f * ad;
	if (alpha <= 0) return;

	const C2D_Image *img = art_front(g, view[vi]);
	float h = BOX_H * scale;
	float w = h * cover_aspect(g, img);
	float x = cx - w / 2, y = BASE_Y - h;

	// shadow
	ui_rect(x + 3, y + 5, w, h, C2D_Color32(0, 0, 0, (u8)(110 * alpha)));
	cover_draw(g, view[vi], img, x, y, w, h, alpha);
	award_frame(g, x, y, w, h, scale, alpha);
}

void carousel_draw_top(void)
{
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, BASE_Y, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_IN, COL_BG_TOP_IN);
	C2D_DrawRectangle(0, BASE_Y, 0.5f, TOP_W, TOP_H - BASE_Y, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_FLOOR, COL_FLOOR);

	// "DS  ·  ALL GAMES  ·  25   L / R", the sort and filters in use under it
	char head[80], page[32];
	size_t n = 0;
	for (const char *p = carousel_page_name(); *p && n < sizeof(page) - 1; p++) page[n++] = toupper((u8)*p);
	page[n] = 0;
	snprintf(head, sizeof(head), "%s  \xC2\xB7  %s  \xC2\xB7  %d   L / R", plat_name(plat), page, view_count);
	ui_text(head, 12, 8, 0.45f, COL_TEXT_DIM, C2D_AlignLeft);
	char tags[96];
	carousel_tags(tags, sizeof(tags));
	if (tags[0]) ui_text(tags, 12, 24, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft);
	// the percentage only if the header leaves room for it
	bool pct = 12 + ui_text_width(head, 0.45f) + 16 <= TOP_W - 12 - ui_status_width(0.45f, true);
	ui_status(TOP_W - 12, 8, 0.45f, COL_TEXT_DIM, pct);

	if (!view_count) {
		if (!carousel_platform_count(plat)) {
			ui_text("No games found", TOP_W / 2, 90, 0.7f, COL_TEXT, C2D_AlignCenter);
			if (plat != PLAT_3DS) {
				ui_text(plat == PLAT_DS ? "DS ROMs: /roms/nds, /roms/ds or /nds" : "GBA ROMs: /roms/gba or /gba",
				        TOP_W / 2, 120, 0.45f, COL_TEXT_DIM, C2D_AlignCenter);
				ui_text("(or rom_dir= lines in /3ds/menu/config.ini)", TOP_W / 2, 136, 0.45f, COL_TEXT_DIM, C2D_AlignCenter);
			}
		} else {
			ui_text("No games here", TOP_W / 2, 90, 0.7f, COL_TEXT, C2D_AlignCenter);
			ui_text("L / R: another page.  START: Sort & Filter.", TOP_W / 2, 120, 0.45f, COL_TEXT_DIM, C2D_AlignCenter);
		}
		return;
	}

	// Covers to have ready, nearest first and the way we're scrolling before the other way.
	// (Called after C3D_FrameBegin: a slot reused here is no longer read by the GPU.)
	int ahead = sel >= pos ? 1 : -1;
	for (int k = 0; k <= VISIBLE + 2; k++) {
		for (int t = 0; t < 2; t++) {
			if (k == 0 && t) break;
			int vi = sel + (t ? -ahead : ahead) * k;
			if (view_count < 2 * VISIBLE + 2) {
				if (vi < 0 || vi >= view_count) continue;
			} else {
				vi = ((vi % view_count) + view_count) % view_count;
			}
			art_want(&all->g[view[vi]], view[vi]);
		}
	}

	// Far boxes first so nearer ones cover them.
	int base = (int)floorf(pos + 0.5f);
	for (int k = VISIBLE + 1; k >= 0; k--) {
		for (int side = -1; side <= 1; side += 2) {
			if (k == 0 && side == 1) continue;
			int vi = base + side * k;
			float d = vi - pos;
			if (fabsf(d) > VISIBLE + 0.5f) continue;
			if (view_count < 2 * VISIBLE + 2) { // short lists don't wrap
				if (vi < 0 || vi >= view_count) continue;
			} else {
				vi = ((vi % view_count) + view_count) % view_count;
			}
			draw_box(vi, d);
		}
	}

	Game *g = carousel_selected();
	if (pos == sel) games_read_code(g); // once the carousel has stopped
	ui_text_fit(g->name, TOP_W / 2, BASE_Y + 12, 0.65f, COL_TEXT, C2D_AlignCenter, TOP_W - 24);
	if (g->mastered || g->beaten) { // "★ MASTERED" in gold, "BEATEN" in silver
		const char *word = g->mastered ? "MASTERED" : "BEATEN";
		float tw = ui_text_width(word, 0.36f), w = tw + (g->mastered ? 30 : 18);
		float x = TOP_W / 2 - w / 2, y = BASE_Y + 38;
		ui_round_rect(x, y, w, 15, 7.5f, g->mastered ? COL_GOLD : COL_SILVER);
		u32 ink = C2D_Color32(0x3a, 0x2a, 0x00, 0xff);
		if (g->mastered) draw_star(x + 11, y + 7.5f, 5, ink);
		ui_text(word, x + (g->mastered ? 20 : 9), y + 2, 0.36f, ink, C2D_AlignLeft);
	} else {
		ui_round_rect(TOP_W / 2 - 10, BASE_Y + 44, 20, 3, 1.5f, COL_ACCENT);
	}
}

void game_info_draw(Game *g, int idx, bool with_cover)
{
	if (!g) return;
	// "DS  ·  IPKE  ·  USA  ·  English"
	char info[96];
	const char *lang = (g->lang & 6) == 6 ? "English, Japanese" : g->lang & 2 ? "English" : g->lang & 4 ? "Japanese" : "";
	snprintf(info, sizeof(info), "%s%s%s%s%s%s%s", plat_name(g->plat), g->code[0] ? "  \xC2\xB7  " : "", g->code,
	         g->region && g->region != REG_OTHER ? "  \xC2\xB7  " : "", g->region != REG_OTHER ? region_label(g->region) : "",
	         *lang ? "  \xC2\xB7  " : "", lang);
	float y;
	if (with_cover) {
		const C2D_Image *img = art_front(g, idx);
		float a = cover_aspect(g, img), w = 64, h = 64 / a;
		if (h > 57) { h = 57; w = 57 * a; }
		ui_rect(14 + 2, 10 + 3, w, h, C2D_Color32(0, 0, 0, 115));
		cover_draw(g, idx, img, 14, 10, w, h, 1.0f);
		static const Game *done;
		static char lines[2][UI_WRAP_LEN];
		static int nl;
		if (g != done) {
			done = g;
			nl = ui_wrap(g->name, 0.5f, 200, lines, 2);
		}
		for (int i = 0; i < nl; i++) ui_text_fit(lines[i], 88, 11 + i * 18, 0.5f, COL_TEXT, C2D_AlignLeft, 200);
		ui_text_fit(info, 88, 52, 0.38f, COL_TEXT_DIM, C2D_AlignLeft, 200);
		y = 82;
	} else {
		ui_text_fit(info, 14, 10, 0.38f, COL_TEXT_DIM, C2D_AlignLeft, 240);
		y = 30;
	}
	if (g->fav) draw_star(BOT_W - 22, with_cover ? 18 : 15, 7, COL_ACCENT);
	char v[64];
	if (g->ra) {
		// "3 / 125  ·  (coin) 28 / 1347": gold when mastered, silver when beaten
		u32 col = g->mastered ? COL_GOLD : g->beaten ? COL_SILVER : COL_TEXT;
		ui_text("Achievements", 14, y, 0.42f, COL_TEXT_DIM, C2D_AlignLeft);
		char a[16], b[16], pts[40];
		ui_number(a, sizeof(a), g->pts_got);
		ui_number(b, sizeof(b), g->pts_total);
		snprintf(pts, sizeof(pts), "%s / %s", a, b);
		float left = g->pts_total ? ui_points_right(BOT_W - 14, y, pts, 0.42f, col) : BOT_W - 14 + 8;
		if (g->ach_total) snprintf(v, sizeof(v), "%d / %d%s", g->ach_got, g->ach_total, g->pts_total ? "  \xC2\xB7" : "");
		else snprintf(v, sizeof(v), "%d unlocked", g->ach_got);
		ui_text(v, left - 6, y, 0.42f, col, C2D_AlignRight);
		ui_bar_color(14, y + 17, BOT_W - 28, g->ach_got, g->ach_total, g->mastered ? COL_GOLD : g->beaten ? COL_SILVER : COL_GOT);
		y += 32;
	}
	if (g->plays) {
		time_t t = g->last_played;
		char when[24];
		strftime(when, sizeof(when), "%d %b %Y", localtime(&t));
		snprintf(v, sizeof(v), "%u time%s, last %s", g->plays, g->plays == 1 ? "" : "s", when);
	} else {
		snprintf(v, sizeof(v), "Not yet");
	}
	ui_kv(y, "Played", v);
	y += 18;
	// gameinfo.txt: "RPG, Adventure  ·  2009  ·  4.4 / 5"
	if (g->genres || g->year || g->rating) {
		v[0] = 0;
		int shown = 0;
		for (int k = 0; k < lib_genre_count() && shown < 2; k++)
			if (g->genres & (1u << k)) {
				snprintf(v + strlen(v), sizeof(v) - strlen(v), "%s%s", shown ? ", " : "", lib_genre(k));
				shown++;
			}
		if (g->year) snprintf(v + strlen(v), sizeof(v) - strlen(v), "%s%u", v[0] ? "  \xC2\xB7  " : "", g->year);
		if (g->rating) snprintf(v + strlen(v), sizeof(v) - strlen(v), "%s%u.%u / 5", v[0] ? "  \xC2\xB7  " : "", g->rating / 10, g->rating % 10);
		ui_kv(y, "Genre", v);
		y += 18;
	}
	// what's in its box
	static const char *kinds[] = {"Front", "Back", "Spine", "Cart"};
	v[0] = 0;
	for (int k = 0; k < ART_KINDS; k++)
		if (art_has(k, g)) snprintf(v + strlen(v), sizeof(v) - strlen(v), "%s%s", v[0] ? " \xC2\xB7 " : "", kinds[k]);
	if (g->manual) snprintf(v + strlen(v), sizeof(v) - strlen(v), "%sManual", v[0] ? " \xC2\xB7 " : "");
	if (g->plat != PLAT_3DS || v[0]) {
		ui_kv(y, "In the box", v[0] ? v : "No pictures yet");
		y += 18;
	}
	// Mastered (or beaten): a panel of its own (not with the cover: the grid has no room)
	if (!with_cover && (g->mastered || g->beaten)) {
		u32 col = g->mastered ? COL_GOLD : COL_SILVER;
		float py = y + 4;
		ui_round_rect(14, py, BOT_W - 28, 40, 8, (col & 0x00ffffff) | 0x80000000u);
		ui_round_rect(15, py + 1, BOT_W - 30, 38, 7, COL_BG_BOT);
		ui_round_rect(15, py + 1, BOT_W - 30, 38, 7, (col & 0x00ffffff) | 0x20000000u);
		time_t t = g->done_at;
		char when[24], line[96];
		strftime(when, sizeof(when), "%d %b %Y", localtime(&t));
		if (g->mastered) draw_star(30, py + 13, 6, col);
		snprintf(line, sizeof(line), "%s %s", g->mastered ? "Mastered" : "Beaten", when);
		ui_text(line, g->mastered ? 41 : 26, py + 6, 0.46f, col, C2D_AlignLeft);
		int days = g->first_at && g->done_at >= g->first_at ? (int)((g->done_at - g->first_at) / 86400) + 1 : 0;
		char pts[24];
		ui_number(pts, sizeof(pts), g->pts_got);
		if (g->mastered)
			snprintf(line, sizeof(line), "All %d achievements and %s points, in %d day%s", g->ach_total, pts, days, days == 1 ? "" : "s");
		else
			snprintf(line, sizeof(line), "Every progression achievement and a win condition");
		ui_text_fit(line, 26, py + 23, 0.36f, (col & 0x00ffffff) | 0xb0000000u, C2D_AlignLeft, BOT_W - 52);
	}
}

// A mastered (gold, with a star at its corner) or beaten (silver) game's box gets a frame; s: the
// box's scale (the frame and star grow with it), alpha its fade.
void award_frame(const Game *g, float x, float y, float w, float h, float s, float alpha)
{
	if (!g->mastered && !g->beaten) return;
	u32 col = g->mastered ? COL_GOLD : COL_SILVER;
	col = (col & 0x00ffffff) | (u32)(alpha * 255) << 24;
	float t = 2.5f * s;
	ui_rect(x - t, y - t, w + 2 * t, t, col);
	ui_rect(x - t, y + h, w + 2 * t, t, col);
	ui_rect(x - t, y, t, h, col);
	ui_rect(x + w, y, t, h, col);
	if (g->mastered) {
		float r = 10 * s;
		C2D_DrawCircleSolid(x + w, y, 0.5f, r, col);
		draw_star(x + w, y, r * 0.7f, C2D_Color32(0x3a, 0x2a, 0x00, (u8)(alpha * 255)));
	}
}

void carousel_draw_bottom(const char *status)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	if (view_count) game_info_draw(carousel_selected(), view[sel], false);
	if (status && *status) ui_text_fit(status, BOT_W / 2, 166, 0.4f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	ui_chips(carousel_chips, 6);
}
