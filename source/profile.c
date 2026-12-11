#include "profile.h"
#include "art.h"
#include "menu.h"
#include "pictures.h"
#include "ra.h"
#include "ui.h"
#include "users.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_UNLOCKS 1000   // the Recent page's newest (the counts use them all)
#define ROWS 5
#define ROW_Y 82
#define ROW_H 31
#define BADGE 32
#define BADGE_SLOTS 12
#define NO_POINTS 0xffff

enum { PG_RECENT, PG_GAMES, PG_SYSTEMS, PAGES };
static const char *page_names[PAGES] = {"Recent", "Games", "Systems"};
static const char *sys_names[PLAT_COUNT] = {"Nintendo 3DS", "Nintendo DS", "Game Boy Advance"};

typedef struct {
	u32 id, when;
	u16 pts;
	s16 game;          // index in pgames
	char title[64];
	char desc[160];
} PUnlock;

typedef struct {
	char rom[160];
	char name[96];     // the ROM's name without its tags
	u64 key;
	Game *g;           // on the card, or NULL
	int gi;            // its index in the game list (art), -1
	int got, pts;
	u32 first, last;
} PGame;

static GameList *all;
static u64 *keys;      // every game's name hash, and its index, sorted: finding a ROM's game
static int *key_idx;
static PUnlock *unl;
static int nunl;
static PGame *pgames;
static int npg;
static int *gorder;    // the Games page: pgames by their latest unlock
static RaTotals tot;
static int page, sel[PAGES], first[PAGES];
static struct { int games, with, unlocks, points, mastered, beaten; } sys[PLAT_COUNT];
static char msg[96];
static char wrapped[3][UI_WRAP_LEN];
static int nwrapped, wrapped_for = -1;

static u64 fnv64(const char *s)
{
	u64 h = 0xcbf29ce484222325ULL;
	while (*s) h = (h ^ (u8)*s++) * 0x100000001b3ULL;
	return h;
}

// ---- the game list's hashes ----

static int cmp_key(const void *a, const void *b)
{
	u64 x = keys[*(const int *)a], y = keys[*(const int *)b];
	return x < y ? -1 : x > y;
}

void profile_init(GameList *games)
{
	all = games;
	free(keys);
	free(key_idx);
	int n = games->count ? games->count : 1;
	keys = malloc(sizeof(u64) * n);
	key_idx = malloc(sizeof(int) * n);
	if (!keys || !key_idx) return;
	for (int i = 0; i < games->count; i++) {
		keys[i] = fnv64(games->g[i].stem);
		key_idx[i] = i;
	}
	qsort(key_idx, games->count, sizeof(int), cmp_key);
}

static int game_of(u64 key)
{
	if (!keys || !key_idx) return -1;
	int lo = 0, hi = all->count;
	while (lo < hi) {
		int mid = (lo + hi) / 2;
		if (keys[key_idx[mid]] < key) lo = mid + 1;
		else hi = mid;
	}
	return lo < all->count && keys[key_idx[lo]] == key ? key_idx[lo] : -1;
}

// ---- reading the unlocks ----

static void short_name(char *out, size_t n, const char *rom)
{
	snprintf(out, n, "%.*s", (int)n - 1, rom); // (cut short: the tags go anyway)
	char *p = strstr(out, " (");
	if (p) *p = 0;
}

static int cmp_when(const void *a, const void *b)
{
	u32 x = ((const PUnlock *)a)->when, y = ((const PUnlock *)b)->when;
	return x > y ? -1 : x < y;
}

static int cmp_last(const void *a, const void *b)
{
	u32 x = pgames[*(const int *)a].last, y = pgames[*(const int *)b].last;
	return x > y ? -1 : x < y;
}

static void field(char **s, char *out, size_t n)
{
	char *t = strchr(*s, '\t');
	size_t len = t ? (size_t)(t - *s) : strlen(*s);
	if (out) snprintf(out, n, "%.*s", (int)len, *s);
	*s += len + (t ? 1 : 0);
}

// A game's set (its .txt): the titles, descriptions and points of its unlocks.
static void read_titles(int k)
{
	char path[320];
	snprintf(path, sizeof(path), MENU_DIR "/ra/%s.txt", pgames[k].rom);
	FILE *f = fopen(path, "rb");
	if (!f) return;
	static char line[2048];
	while (fgets(line, sizeof(line), f)) {
		if (strncmp(line, "ach\t", 4)) continue;
		line[strcspn(line, "\r\n")] = 0;
		char *s = line + 4, num[16], pts[16];
		field(&s, num, sizeof(num));
		u32 id = strtoul(num, NULL, 10);
		field(&s, pts, sizeof(pts));
		field(&s, NULL, 0); // type
		field(&s, NULL, 0); // badge
		for (int i = 0; i < nunl; i++) {
			PUnlock *u = &unl[i];
			if (u->game != k || u->id != id) continue;
			char *t = s;
			field(&t, u->title, sizeof(u->title));
			field(&t, u->desc, sizeof(u->desc));
			if (u->pts == NO_POINTS) u->pts = (u16)strtoul(pts, NULL, 10);
		}
	}
	fclose(f);
}

static void load(void)
{
	free(unl);
	free(pgames);
	free(gorder);
	unl = NULL;
	pgames = NULL;
	gorder = NULL;
	nunl = npg = 0;
	int user = users_current();
	ra_user_totals(user, &tot);
	char path[160];
	users_path(user, "ra/unlocks.txt", path, sizeof(path), false);
	FILE *f = fopen(path, "rb");
	int cap = 0, gcap = 0;
	if (f) {
		char line[512];
		while (fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\r\n")] = 0;
			char *s = line, rom[160], num[16], when[16], pts[16];
			field(&s, rom, sizeof(rom));
			field(&s, num, sizeof(num));
			field(&s, when, sizeof(when));
			field(&s, pts, sizeof(pts));
			u32 id = strtoul(num, NULL, 10);
			if (!id || !rom[0]) continue;
			u64 key = fnv64(rom);
			int k = 0;
			while (k < npg && pgames[k].key != key) k++;
			if (k == npg) {
				if (npg == gcap) {
					PGame *m = realloc(pgames, sizeof(PGame) * (gcap = gcap ? gcap * 2 : 32));
					if (!m) break;
					pgames = m;
				}
				PGame *p = &pgames[npg++];
				memset(p, 0, sizeof(*p));
				snprintf(p->rom, sizeof(p->rom), "%s", rom);
				short_name(p->name, sizeof(p->name), rom);
				p->key = key;
				p->gi = game_of(key);
				p->g = p->gi >= 0 ? &all->g[p->gi] : NULL;
				if (p->g) snprintf(p->name, sizeof(p->name), "%s", p->g->name);
			}
			if (nunl == cap) {
				PUnlock *m = realloc(unl, sizeof(PUnlock) * (cap = cap ? cap * 2 : 128));
				if (!m) break;
				unl = m;
			}
			PUnlock *u = &unl[nunl++];
			memset(u, 0, sizeof(*u));
			u->id = id;
			u->when = strtoul(when, NULL, 10);
			u->pts = pts[0] ? (u16)strtoul(pts, NULL, 10) : NO_POINTS;
			u->game = (s16)k;
		}
		fclose(f);
	}
	if (nunl) qsort(unl, nunl, sizeof(PUnlock), cmp_when);
	if (nunl > MAX_UNLOCKS) nunl = MAX_UNLOCKS; // the counts come from the games' figures below
	for (int k = 0; k < npg; k++) read_titles(k);
	for (int i = 0; i < nunl; i++) {
		PGame *p = &pgames[unl[i].game];
		p->got++;
		p->pts += unl[i].pts == NO_POINTS ? 0 : unl[i].pts;
		if (unl[i].when > p->last) p->last = unl[i].when;
		if (unl[i].when && (!p->first || unl[i].when < p->first)) p->first = unl[i].when;
		if (!unl[i].title[0]) snprintf(unl[i].title, sizeof(unl[i].title), "Achievement %lu", (unsigned long)unl[i].id);
	}
	gorder = malloc(sizeof(int) * (npg ? npg : 1));
	if (gorder) {
		for (int k = 0; k < npg; k++) gorder[k] = k;
		if (npg) qsort(gorder, npg, sizeof(int), cmp_last);
	}
	// Systems: the games' own figures (ra_index: the one playing's)
	memset(sys, 0, sizeof(sys));
	for (int i = 0; i < all->count; i++) {
		const Game *g = &all->g[i];
		if (g->plat >= PLAT_COUNT) continue;
		sys[g->plat].games++;
		sys[g->plat].with += g->ach_got > 0;
		sys[g->plat].unlocks += g->ach_got;
		sys[g->plat].points += g->pts_got;
		sys[g->plat].mastered += g->mastered;
		sys[g->plat].beaten += g->beaten && !g->mastered;
	}
}

static int count_of(int p) { return p == PG_RECENT ? nunl : p == PG_GAMES ? (gorder ? npg : 0) : PLAT_COUNT; }

void profile_enter(void)
{
	load();
	msg[0] = 0;
	wrapped_for = -1;
	for (int p = 0; p < PAGES; p++) {
		int n = count_of(p);
		if (sel[p] >= n) sel[p] = n ? n - 1 : 0;
		if (first[p] > sel[p]) first[p] = sel[p];
		if (first[p] < sel[p] - ROWS + 1) first[p] = sel[p] - ROWS + 1;
		if (first[p] < 0) first[p] = 0;
	}
}

void profile_latest(int user, char *out, size_t size)
{
	out[0] = 0;
	char path[160];
	users_path(user, "ra/unlocks.txt", path, sizeof(path), false);
	FILE *f = fopen(path, "rb");
	if (!f) return;
	char line[512], best_rom[160] = "";
	u32 best = 0, best_id = 0;
	bool any = false;
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *s = line, rom[160], num[16], when[16];
		field(&s, rom, sizeof(rom));
		field(&s, num, sizeof(num));
		field(&s, when, sizeof(when));
		u32 id = strtoul(num, NULL, 10), w = strtoul(when, NULL, 10);
		if (!id) continue;
		if (!any || w >= best) {
			any = true;
			best = w;
			best_id = id;
			snprintf(best_rom, sizeof(best_rom), "%s", rom);
		}
	}
	fclose(f);
	if (!any) return;
	char name[96], title[64] = "";
	short_name(name, sizeof(name), best_rom);
	snprintf(path, sizeof(path), MENU_DIR "/ra/%s.txt", best_rom);
	f = fopen(path, "rb");
	if (f) {
		static char l[2048];
		while (fgets(l, sizeof(l), f)) {
			if (strncmp(l, "ach\t", 4)) continue;
			l[strcspn(l, "\r\n")] = 0;
			char *s = l + 4, num[16];
			field(&s, num, sizeof(num));
			if (strtoul(num, NULL, 10) != best_id) continue;
			field(&s, NULL, 0);
			field(&s, NULL, 0);
			field(&s, NULL, 0);
			field(&s, title, sizeof(title));
			break;
		}
		fclose(f);
	}
	snprintf(out, size, "%s  \xC2\xB7  %s", title[0] ? title : "An achievement", name);
}

Game *profile_game(void)
{
	int s = sel[page];
	if (page == PG_RECENT && s < nunl) return pgames[unl[s].game].g;
	if (page == PG_GAMES && gorder && s < npg) return pgames[gorder[s]].g;
	return NULL;
}

// ---- badges: a few kept, read from each game's .bdg as they're shown ----

typedef struct { u64 key; u32 id; bool made, ok; u32 used; C3D_Tex tex; C2D_Image img; } BSlot;
static BSlot bslots[BADGE_SLOTS];
static u32 btick;
static const Tex3DS_SubTexture bsub = {BADGE, BADGE, 0.0f, 1.0f, 1.0f, 0.0f};
static struct { u64 key; u32 id; int game; } want[8];
static int nwant;

static const C2D_Image *badge(int game, u32 id)
{
	u64 key = pgames[game].key;
	for (int i = 0; i < BADGE_SLOTS; i++) {
		BSlot *s = &bslots[i];
		if (s->made && s->key == key && s->id == id) {
			s->used = btick;
			return s->ok ? &s->img : NULL;
		}
	}
	for (int i = 0; i < nwant; i++)
		if (want[i].key == key && want[i].id == id) return NULL;
	if (nwant < (int)(sizeof(want) / sizeof(want[0]))) want[nwant++] = (typeof(want[0])){key, id, game};
	return NULL;
}

static void read_badge(BSlot *s, int game, u32 id)
{
	s->ok = false;
	char path[320];
	snprintf(path, sizeof(path), MENU_DIR "/ra/%s.bdg", pgames[game].rom);
	FILE *f = fopen(path, "rb");
	if (!f) return;
	u8 hdr[16];
	u32 n = 0;
	if (fread(hdr, 16, 1, f) == 1 && !memcmp(hdr, "BDG1", 4)) {
		memcpy(&n, hdr + 4, 4);
		for (u32 k = 0; k < n && k < 4096; k++) {
			u32 v;
			if (fread(&v, 4, 1, f) != 1) break;
			if (v != id) continue;
			long off = 16 + (long)n * 4 + (long)k * BADGE * BADGE * 2 * 2;
			s->ok = fseek(f, off, SEEK_SET) == 0 && fread(s->tex.data, BADGE * BADGE * 2, 1, f) == 1;
			break;
		}
	}
	fclose(f);
	if (s->ok) C3D_TexFlush(&s->tex);
}

void profile_frame(void)
{
	btick++;
	int done = 0;
	for (int w = 0; w < nwant && done < 2; w++, done++) {
		BSlot *v = NULL;
		for (int i = 0; i < BADGE_SLOTS; i++) {
			BSlot *s = &bslots[i];
			if (!s->made) { v = s; break; }
			if (s->used + 1 >= btick) continue; // shown last frame: keep
			if (!v || s->used < v->used) v = s;
		}
		if (!v) break;
		if (!v->made) {
			if (!C3D_TexInit(&v->tex, BADGE, BADGE, GPU_RGB565)) break;
			C3D_TexSetFilter(&v->tex, GPU_LINEAR, GPU_LINEAR);
			v->img = (C2D_Image){&v->tex, &bsub};
			v->made = true;
		}
		v->key = want[w].key;
		v->id = want[w].id;
		v->used = btick;
		read_badge(v, want[w].game, want[w].id);
	}
	nwant = 0;
}

// ---- drawing ----

static void when_text(u32 t, char *out, size_t n, bool with_time)
{
	if (!t) {
		snprintf(out, n, "-");
		return;
	}
	time_t now = time(NULL), tt = t;
	struct tm a = *localtime(&now), b = *localtime(&tt);
	if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) strftime(out, n, with_time ? "Today %H:%M" : "Today", &b);
	else if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday + 1) strftime(out, n, "Yesterday", &b);
	else strftime(out, n, a.tm_year == b.tm_year ? "%d %b" : "%d %b %Y", &b);
}

static void hues(const Game *g, u64 key, u32 *c1, u32 *c2)
{
	u32 c = g ? g->color : (u32)key;
	*c1 = C2D_Color32(0x60 + (c & 0x7f), 0x60 + ((c >> 8) & 0x7f), 0x60 + ((c >> 16) & 0x7f), 0xff);
	*c2 = C2D_Color32(0x10 + ((c >> 8) & 0x3f), 0x10 + ((c >> 16) & 0x3f), 0x20 + ((c >> 24) & 0x3f), 0xff);
}

// A game's box in a size x size square (its colour when there's no art).
static void game_box(const PGame *p, float x, float y, float size)
{
	const C2D_Image *img = NULL;
	if (p->g) {
		art_want(p->g, p->gi);
		img = art_front(p->g, p->gi);
	}
	if (img) {
		float a = (float)img->subtex->width / img->subtex->height, w = size, h = size;
		if (a > 1) h = size / a;
		else w = size * a;
		C2D_DrawImageAt(*img, x + (size - w) / 2, y + (size - h) / 2, 0.5f, NULL, w / img->subtex->width, h / img->subtex->height);
	} else {
		u32 c1, c2;
		hues(p->g, p->key, &c1, &c2);
		C2D_DrawRectangle(x, y, 0.5f, size, size, c1, c1, c2, c2);
	}
}

static void draw_badge(int game, u32 id, float x, float y, float size)
{
	const C2D_Image *b = badge(game, id);
	if (b) C2D_DrawImageAt(*b, x, y, 0.5f, NULL, size / BADGE, size / BADGE);
	else ui_round_rect(x, y, size, size, 3, COL_BUTTON);
}

static u32 award_color(const Game *g) { return !g ? COL_GOT : g->mastered ? COL_GOLD : g->beaten ? COL_SILVER : COL_GOT; }

void profile_draw_top(void)
{
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, TOP_H, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_IN, COL_BG_TOP_IN);
	int cur = users_current();
	const User *u = users_get(cur);
	pic_draw_user(cur, 12, 8, 40);
	ui_text_fit(u ? u->name : "", 60, 10, 0.6f, COL_TEXT, C2D_AlignLeft, 84);
	char v[32];
	ui_number(v, sizeof(v), tot.points);
	ui_coin(60, 31, 1);
	ui_text(v, 60 + COIN_W + 4, 32, 0.42f, COL_GOLD, C2D_AlignLeft);
	struct { int n; const char *label; u32 color; } st[4] = {
		{tot.unlocks, "UNLOCKED", COL_TEXT}, {tot.games, "GAMES", COL_TEXT},
		{tot.beaten, "BEATEN", COL_SILVER}, {tot.mastered, "MASTERED", COL_GOLD},
	};
	for (int i = 0; i < 4; i++) {
		float x = 179 + i * 60;
		ui_number(v, sizeof(v), st[i].n);
		ui_text(v, x, 24, 0.5f, st[i].color, C2D_AlignCenter);
		ui_text(st[i].label, x, 42, 0.3f, COL_TEXT_FAINT, C2D_AlignCenter);
	}
	// the pages
	float x = 14;
	for (int p = 0; p < PAGES; p++) {
		float w = ui_text_width(page_names[p], 0.38f) + 18;
		if (p == page) ui_round_rect(x, 57, w, 18, 9, COL_ACCENT);
		ui_text(page_names[p], x + w / 2, 59, 0.38f, p == page ? COL_ACCENT_INK : COL_TEXT_DIM, C2D_AlignCenter);
		x += w + 6;
	}
	ui_text("L / R", x + 4, 60, 0.32f, COL_TEXT_FAINT, C2D_AlignLeft);
	int n = count_of(page);
	snprintf(v, sizeof(v), "%d", n);
	ui_text(v, TOP_W - 12, 60, 0.36f, COL_TEXT_FAINT, C2D_AlignRight);
	if (!n) {
		ui_text(page == PG_SYSTEMS ? "" : "No achievements unlocked yet", TOP_W / 2, 130, 0.5f, COL_TEXT_DIM, C2D_AlignCenter);
		return;
	}
	for (int r = 0; r < ROWS; r++) {
		int i = first[page] + r;
		if (i >= n) break;
		float y = ROW_Y + r * ROW_H;
		if (i == sel[page]) {
			ui_round_rect(10, y, 380, 30, 7, COL_ACCENT);
			ui_round_rect(11, y + 1, 378, 28, 6, COL_BUTTON_LINE);
		}
		char sub[160], pts[24], w[24];
		if (page == PG_RECENT) {
			const PUnlock *a = &unl[i];
			draw_badge(a->game, a->id, 16, y + 3, 24);
			ui_text_fit(a->title, 48, y + 3, 0.42f, COL_TEXT, C2D_AlignLeft, 270);
			when_text(a->when, w, sizeof(w), true);
			snprintf(sub, sizeof(sub), "%s  \xC2\xB7  %s", pgames[a->game].name, w);
			ui_text_fit(sub, 48, y + 17, 0.32f, COL_TEXT_FAINT, C2D_AlignLeft, 270);
			ui_number(pts, sizeof(pts), a->pts == NO_POINTS ? 0 : a->pts);
			ui_points_right(382, y + 8, pts, 0.38f, COL_GOLD);
		} else if (page == PG_GAMES) {
			const PGame *p = &pgames[gorder[i]];
			game_box(p, 16, y + 3, 24);
			ui_text_fit(p->name, 48, y + 3, 0.42f, COL_TEXT, C2D_AlignLeft, 190);
			const Game *g = p->g;
			int total = g ? g->ach_total : 0, got = g ? g->ach_got : p->got;
			if (total) snprintf(sub, sizeof(sub), "%s  \xC2\xB7  %d of %d%s", plat_name(g->plat), got, total,
			                    g->mastered ? "  \xC2\xB7  MASTERED" : g->beaten ? "  \xC2\xB7  BEATEN" : "");
			else snprintf(sub, sizeof(sub), "%d unlocked%s", got, g ? "" : "  \xC2\xB7  not on the card");
			ui_text_fit(sub, 48, y + 17, 0.32f, g && (g->mastered || g->beaten) ? award_color(g) : COL_TEXT_FAINT, C2D_AlignLeft, 190);
			if (total) ui_bar_color(250, y + 14, 70, got, total, award_color(g));
			ui_number(pts, sizeof(pts), g ? g->pts_got : p->pts);
			ui_points_right(382, y + 8, pts, 0.38f, COL_GOLD);
		} else {
			ui_text(sys_names[i], 16, y + 3, 0.42f, COL_TEXT, C2D_AlignLeft);
			snprintf(sub, sizeof(sub), "%d unlocked in %d game%s  \xC2\xB7  %d mastered  \xC2\xB7  %d beaten", sys[i].unlocks,
			         sys[i].with, sys[i].with == 1 ? "" : "s", sys[i].mastered, sys[i].beaten);
			ui_text_fit(sub, 16, y + 17, 0.32f, COL_TEXT_FAINT, C2D_AlignLeft, 300);
			ui_number(pts, sizeof(pts), sys[i].points);
			ui_points_right(382, y + 8, pts, 0.38f, COL_GOLD);
		}
	}
}

static Chip chips[6];
static int nchips;

static void make_chips(void)
{
	nchips = 0;
	Game *g = profile_game();
	if (page != PG_SYSTEMS) chips[nchips++] = (Chip){"A", "Game's achievements", g && g->ra ? KEY_A : 0, true};
	if (page == PG_GAMES) chips[nchips++] = (Chip){"X", "Play", g ? KEY_X : 0, false};
	chips[nchips++] = (Chip){"\xE2\x86\x91\xE2\x86\x93", "Move", 0, false};
	chips[nchips++] = (Chip){"L/R", "Page", KEY_R, false};
	if (page != PG_GAMES) chips[nchips++] = (Chip){"START", "Options", KEY_START, false};
	chips[nchips++] = (Chip){"B", "Back", KEY_B, false};
}

void profile_draw_bottom(const char *status)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	char v[160], w[32], a[24], b[24];
	int s = sel[page];
	if (page == PG_RECENT && s < nunl) {
		const PUnlock *u = &unl[s];
		const PGame *p = &pgames[u->game];
		when_text(u->when, w, sizeof(w), true);
		snprintf(v, sizeof(v), "UNLOCKED %s  \xC2\xB7  %s", w, p->name);
		for (char *c = v; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
		ui_text_fit(v, 14, 10, 0.38f, COL_TEXT_DIM, C2D_AlignLeft, BOT_W - 28);
		draw_badge(u->game, u->id, 14, 30, 48);
		ui_text_fit(u->title, 72, 32, 0.6f, COL_TEXT, C2D_AlignLeft, BOT_W - 86);
		ui_number(a, sizeof(a), u->pts == NO_POINTS ? 0 : u->pts);
		snprintf(v, sizeof(v), "%s points", a);
		ui_coin(72, 55, 1);
		ui_text(v, 72 + COIN_W + 4, 56, 0.42f, COL_GOLD, C2D_AlignLeft);
		if (wrapped_for != s) {
			nwrapped = ui_wrap(u->desc, 0.42f, BOT_W - 28, wrapped, 3);
			wrapped_for = s;
		}
		for (int i = 0; i < nwrapped; i++)
			ui_text_fit(wrapped[i], 14, 88 + i * 15, 0.42f, COL_TEXT_SOFT, C2D_AlignLeft, BOT_W - 28);
		if (p->g && p->g->ach_total) {
			ui_number(a, sizeof(a), p->g->pts_got);
			ui_number(b, sizeof(b), p->g->pts_total);
			snprintf(v, sizeof(v), "%d of %d  \xC2\xB7  %s of %s points", p->g->ach_got, p->g->ach_total, a, b);
			ui_kv(136, p->name, v);
			ui_bar_color(14, 154, BOT_W - 28, p->g->ach_got, p->g->ach_total, award_color(p->g));
		} else if (!p->g) {
			ui_kv(136, p->name, "not on the card");
		}
	} else if (page == PG_GAMES && gorder && s < npg) {
		const PGame *p = &pgames[gorder[s]];
		const Game *g = p->g;
		when_text(p->last, w, sizeof(w), false);
		snprintf(v, sizeof(v), "%s  \xC2\xB7  LAST UNLOCK %s", g ? sys_names[g->plat] : "NOT ON THE CARD", w);
		for (char *c = v; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
		ui_text_fit(v, 14, 10, 0.38f, COL_TEXT_DIM, C2D_AlignLeft, BOT_W - 28);
		game_box(p, 14, 28, 48);
		ui_text_fit(p->name, 72, 30, 0.6f, COL_TEXT, C2D_AlignLeft, BOT_W - 86);
		int got = g ? g->ach_got : p->got, total = g ? g->ach_total : 0;
		if (total) snprintf(v, sizeof(v), "%s%d of %d unlocked", g->mastered ? "MASTERED  \xC2\xB7  " : g->beaten ? "BEATEN  \xC2\xB7  " : "", got, total);
		else snprintf(v, sizeof(v), "%d unlocked", got);
		ui_text_fit(v, 72, 54, 0.42f, g && (g->mastered || g->beaten) ? award_color(g) : COL_TEXT_SOFT, C2D_AlignLeft, BOT_W - 86);
		if (g && g->pts_total) {
			ui_number(a, sizeof(a), g->pts_got);
			ui_number(b, sizeof(b), g->pts_total);
			snprintf(v, sizeof(v), "%s of %s", a, b);
			ui_kv(92, "Points", v);
			ui_bar_color(14, 110, BOT_W - 28, g->pts_got, g->pts_total, award_color(g));
		} else {
			ui_number(a, sizeof(a), p->pts);
			ui_kv(92, "Points", a);
		}
		when_text(p->first, w, sizeof(w), false);
		ui_kv(122, "First unlock", w);
		if (g) {
			snprintf(v, sizeof(v), "%u time%s", g->plays, g->plays == 1 ? "" : "s");
			ui_kv(140, "Played", v);
		}
	} else if (page == PG_SYSTEMS && s < PLAT_COUNT) {
		snprintf(v, sizeof(v), "%s", sys_names[s]);
		for (char *c = v; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
		ui_text(v, 14, 10, 0.38f, COL_TEXT_DIM, C2D_AlignLeft);
		snprintf(v, sizeof(v), "%d game%s", sys[s].games, sys[s].games == 1 ? "" : "s");
		ui_text(v, 14, 26, 0.6f, COL_TEXT, C2D_AlignLeft);
		snprintf(v, sizeof(v), "%d in %d game%s", sys[s].unlocks, sys[s].with, sys[s].with == 1 ? "" : "s");
		ui_kv(62, "Unlocked", v);
		ui_number(a, sizeof(a), sys[s].points);
		ui_kv(80, "Points", a);
		snprintf(v, sizeof(v), "%d", sys[s].mastered);
		ui_kv(98, "Mastered", v);
		snprintf(v, sizeof(v), "%d", sys[s].beaten);
		ui_kv(116, "Beaten", v);
	} else {
		ui_text("Unlocks show up here as you play.", BOT_W / 2, 80, 0.45f, COL_TEXT_FAINT, C2D_AlignCenter);
	}
	const char *line = msg[0] ? msg : status;
	if (line && *line) ui_text_fit(line, BOT_W / 2, 170, 0.38f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	make_chips();
	ui_chips(chips, nchips);
}

// ---- input ----

static void move(int to)
{
	int n = count_of(page);
	if (!n) return;
	if (to < 0) to = 0;
	if (to >= n) to = n - 1;
	sel[page] = to;
	if (sel[page] < first[page]) first[page] = sel[page];
	if (sel[page] >= first[page] + ROWS) first[page] = sel[page] - ROWS + 1;
}

static void options(void)
{
	Game *g = profile_game();
	const User *u = users_get(users_current());
	static char title[64];
	snprintf(title, sizeof(title), "OPTIONS  \xC2\xB7  %s", u ? u->name : "");
	for (char *c = title; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
	MenuItem items[7] = {
		{"Game's achievements", "A", ACT_ACHIEVEMENTS, g && g->ra},
		{"Play", "X", ACT_PLAY, g != NULL},
		{"Change picture", NULL, ACT_U_PICTURE, true},
		{"Rename", NULL, ACT_U_RENAME, true},
		{u && u->code ? "Remove passcode" : "Set a passcode", NULL, ACT_U_CODE, true},
		{"Switch user", NULL, ACT_WHO, true},
		{"Back home", "B", ACT_HOME, true},
	};
	menu_open(title, items, 7);
}

CarouselAction profile_update(u32 down, u32 repeat, const touchPosition *touch)
{
	make_chips();
	u32 tapped = ui_chips_touch(chips, nchips, down, touch);
	down |= tapped;
	repeat |= tapped;
	if (repeat & KEY_UP) move(sel[page] - 1);
	if (repeat & KEY_DOWN) move(sel[page] + 1);
	if (down & KEY_L) page = (page + PAGES - 1) % PAGES;
	if (down & KEY_R) page = (page + 1) % PAGES;
	if (down & (KEY_L | KEY_R)) wrapped_for = -1;
	if (down & KEY_START) {
		options();
		return ACT_NONE;
	}
	if (down & KEY_B) return ACT_HOME;
	Game *g = profile_game();
	if ((down & KEY_A) && g && g->ra) return ACT_ACHIEVEMENTS;
	if ((down & KEY_X) && page == PG_GAMES && g) return ACT_PLAY;
	return ACT_NONE;
}

CarouselAction profile_do(int act)
{
	int cur = users_current();
	const User *u = users_get(cur);
	if (!u) return ACT_NONE;
	char text[40] = "";
	if (act == ACT_U_RENAME) {
		if (users_ask_text("Name", u->name, text, sizeof(text))) {
			users_rename(cur, text);
			users_save();
		}
	} else if (act == ACT_U_CODE) {
		if (u->code) {
			users_set_code(cur, "");
			users_save();
			snprintf(msg, sizeof(msg), "No passcode now");
		} else if (users_ask_code("New passcode (numbers)", text, sizeof(text))) {
			users_set_code(cur, text);
			users_save();
			snprintf(msg, sizeof(msg), "Passcode set");
		}
	}
	return ACT_NONE;
}
