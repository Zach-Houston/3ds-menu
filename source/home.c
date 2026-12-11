#include "home.h"
#include "art.h"
#include "library.h"
#include "menu.h"
#include "pictures.h"
#include "profile.h"
#include "ra.h"
#include "ui.h"
#include "users.h"
#include <stdio.h>
#include <time.h>

#define TILE_W 168.0f
#define TILE_H 168.0f
#define TILE_Y 36.0f
#define COVERS 3

static const char *full_names[PLAT_COUNT] = {"Nintendo 3DS", "Nintendo DS", "Game Boy Advance"};
static const char *caps_names[PLAT_COUNT] = {"NINTENDO 3DS", "NINTENDO DS", "GAME BOY ADVANCE"};
static float slide_pos = -1; // the tiles' row, easing towards the chosen one

static GameList *all;
static int chosen = PLAT_DS;
static int covers[PLAT_COUNT][COVERS], ncovers[PLAT_COUNT], counts[PLAT_COUNT];
// for the touchscreen: each system's last played, the user's achievements, mastered, favourites
static int last[PLAT_COUNT], unlocked[PLAT_COUNT], with_unlocks[PLAT_COUNT], mastered[PLAT_COUNT], favs[PLAT_COUNT];
static int points[PLAT_COUNT], beaten[PLAT_COUNT]; // beaten: and not (yet) mastered
static RaTotals mine;      // the one playing's, every system
static bool on_user;       // Up: the one playing is chosen (A their profile), not a system
static char latest[160];   // their latest unlock, "<title>  ·  <game>"
static int last_game = -1; // the game they played last, any system

void home_init(GameList *games)
{
	all = games;
	chosen = lib_get("platform", PLAT_DS) % PLAT_COUNT;
}

// Each tile's boxes (the system's most recently played, then the first by name) and the facts.
void home_enter(void)
{
	// The user's totals and latest unlock read their unlocks.txt and sets' .txt files: each open
	// in ra/ (thousands of files) searches the whole folder, a wait every time this screen came
	// back. Read again only for another user or after an unlock was recorded.
	static int read_user = -1;
	static u32 read_changes;
	if (users_current() != read_user || ra_unlock_changes() != read_changes) {
		ra_user_totals(users_current(), &mine);
		profile_latest(users_current(), latest, sizeof(latest));
		read_user = users_current();
		read_changes = ra_unlock_changes();
	}
	last_game = -1;
	for (int i = 0; i < all->count; i++)
		if (all->g[i].last_played && (last_game < 0 || all->g[i].last_played > all->g[last_game].last_played)) last_game = i;
	for (int p = 0; p < PLAT_COUNT; p++) {
		ncovers[p] = counts[p] = unlocked[p] = with_unlocks[p] = mastered[p] = favs[p] = points[p] = beaten[p] = 0;
		last[p] = -1;
		for (int i = 0; i < all->count; i++) {
			const Game *g = &all->g[i];
			if (g->plat != p) continue;
			counts[p]++;
			unlocked[p] += g->ach_got;
			with_unlocks[p] += g->ach_got > 0;
			mastered[p] += g->mastered;
			beaten[p] += g->beaten && !g->mastered;
			points[p] += g->pts_got;
			favs[p] += g->fav;
			if (g->last_played && (last[p] < 0 || g->last_played > all->g[last[p]].last_played)) last[p] = i;
		}
		for (int k = 0; k < COVERS; k++) {
			int best = -1;
			for (int i = 0; i < all->count; i++) {
				const Game *g = &all->g[i];
				if (g->plat != p) continue;
				bool taken = false;
				for (int j = 0; j < ncovers[p]; j++) taken |= covers[p][j] == i;
				if (taken) continue;
				if (best < 0 || g->last_played > all->g[best].last_played) best = i;
			}
			if (best >= 0) covers[p][ncovers[p]++] = best;
		}
	}
}

int home_platform(void) { return chosen; }

static Chip chips[4];
static int nchips;

static void make_chips(void)
{
	static char open[40];
	snprintf(open, sizeof(open), "Open %s", full_names[chosen]);
	nchips = 0;
	if (on_user) {
		chips[nchips++] = (Chip){"A", "Your profile", KEY_A, true};
		chips[nchips++] = (Chip){"\xE2\x86\x93", "Systems", KEY_DOWN, false};
	} else {
		chips[nchips++] = (Chip){"A", open, KEY_A, true};
		chips[nchips++] = (Chip){"\xE2\x86\x90\xE2\x86\x92", "System", KEY_RIGHT, false};
	}
	chips[nchips++] = (Chip){"START", "Options", KEY_START, false};
	chips[nchips++] = (Chip){"B", users_on() ? "Switch user" : "Users", KEY_B, false};
}

static void options(void)
{
	MenuItem items[4] = {
		{"Open", on_user ? NULL : "A", ACT_PLATFORM, true},
		{"Your profile", on_user ? "A" : NULL, ACT_PROFILE, true},
		{users_on() ? "Switch user" : "Users", "B", ACT_WHO, true},
		{"Leave the menu", NULL, ACT_LEAVE, true},
	};
	menu_open("OPTIONS", items, 4);
}

CarouselAction home_update(u32 down, u32 repeat, const touchPosition *touch)
{
	make_chips();
	u32 tapped = ui_chips_touch(chips, nchips, down, touch);
	down |= tapped;
	repeat |= tapped;
	if (down & KEY_START) {
		options();
		return ACT_NONE;
	}
	if (on_user) {
		// Down (or Left/Right) goes back to the systems, as it left them
		if (down & (KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_CPAD_DOWN | KEY_CPAD_LEFT | KEY_CPAD_RIGHT)) on_user = false;
		else if (down & KEY_A) return ACT_PROFILE;
	} else {
		if (down & (KEY_UP | KEY_CPAD_UP)) on_user = true; // the one playing, at the top left
		if (repeat & (KEY_LEFT | KEY_CPAD_LEFT)) chosen = (chosen + PLAT_COUNT - 1) % PLAT_COUNT;
		if (repeat & (KEY_RIGHT | KEY_CPAD_RIGHT)) chosen = (chosen + 1) % PLAT_COUNT;
		if (down & KEY_A) return ACT_PLATFORM;
	}
	if (down & KEY_B) return ACT_WHO; // "Who's playing?": the screen before this one
	return ACT_NONE;
}

void home_draw_top(void)
{
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, TOP_H, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_IN, COL_BG_TOP_IN);
	ui_status(TOP_W - 12, 8, 0.45f, COL_TEXT_DIM, true);

	// the row of tiles slides to put the chosen one in the middle
	if (slide_pos < 0) slide_pos = chosen;
	slide_pos += (chosen - slide_pos) * 0.25f;
	if (slide_pos - chosen < 0.01f && chosen - slide_pos < 0.01f) slide_pos = chosen;
	for (int p = 0; p < PLAT_COUNT; p++) {
		float x = TOP_W / 2 - TILE_W / 2 + (p - slide_pos) * (TILE_W + 20), y = TILE_Y;
		if (x > TOP_W || x + TILE_W < 0) continue;
		bool on = p == chosen;
		if (on) ui_round_rect(x - 2, y - 2, TILE_W + 4, TILE_H + 4, 12, COL_ACCENT);
		ui_round_rect(x, y, TILE_W, TILE_H, 10, on ? COL_BUTTON_LINE : COL_BUTTON);
		// the boxes, fanned: the most recent in front
		for (int k = ncovers[p] - 1; k >= 0; k--) {
			int i = covers[p][k];
			Game *g = &all->g[i];
			art_want(g, i);
			const C2D_Image *img = art_front(g, i);
			float h = 84 - k * 10, w = h * cover_aspect(g, img);
			float cx = x + TILE_W / 2 + (k == 0 ? 0 : k == 1 ? -38 : 38), bottom = y + 104 - k * 4;
			ui_rect(cx - w / 2 + 3, bottom - h + 4, w, h, C2D_Color32(0, 0, 0, 110));
			cover_draw(g, i, img, cx - w / 2, bottom - h, w, h, k ? 0.8f : 1.0f);
		}
		if (!ncovers[p]) ui_text("No games", x + TILE_W / 2, y + 52, 0.5f, COL_TEXT_FAINT, C2D_AlignCenter);
		ui_text(full_names[p], x + TILE_W / 2, y + 120, 0.6f, on ? COL_TEXT : COL_TEXT_SOFT, C2D_AlignCenter);
		char n[24];
		snprintf(n, sizeof(n), "%d game%s", counts[p], counts[p] == 1 ? "" : "s");
		ui_text(n, x + TILE_W / 2, y + 144, 0.42f, COL_TEXT_DIM, C2D_AlignCenter);
	}
	// the one playing, at the top left: chosen (Up), the systems behind dim
	if (on_user) ui_rect(0, 30, TOP_W, TOP_H - 30, C2D_Color32(0x0c, 0x0f, 0x18, 0x90));
	const User *u = users_get(users_current());
	char pts[24] = "";
	if (mine.points) ui_number(pts, sizeof(pts), mine.points);
	float nx = 36 + ui_text_width(u ? u->name : "", 0.45f) + 10;
	if (on_user) {
		float w = nx - 4 + (pts[0] ? COIN_W + 4 + ui_text_width(pts, 0.45f) + 10 : 0);
		ui_round_rect(4, 1, w, 28, 14, COL_ACCENT);
		ui_round_rect(5.5f, 2.5f, w - 3, 25, 12.5f, COL_BUTTON_LINE);
	}
	pic_draw_user(users_current(), 10, 5, 20);
	ui_text(u ? u->name : "", 36, 8, 0.45f, on_user ? COL_TEXT : COL_TEXT_DIM, C2D_AlignLeft);
	if (pts[0]) { // their points, every system's: "(coin) 1,377"
		ui_coin(nx, 7, 1);
		ui_text(pts, nx + COIN_W + 4, 8, 0.45f, COL_GOLD, C2D_AlignLeft);
	}
	// where you are among the systems
	float dx = TOP_W / 2 - (PLAT_COUNT * 9 + 10) / 2.0f;
	for (int p = 0; p < PLAT_COUNT; p++) {
		float w = p == chosen ? 14 : 4;
		ui_round_rect(dx, TOP_H - 16, w, 4, 2, p == chosen ? COL_ACCENT : C2D_Color32(0x3a, 0x45, 0x66, 0xff));
		dx += w + 5;
	}
}

// Up on the home screen: the one playing, instead of a system (the canvas's H1).
static void draw_user_bottom(const char *status)
{
	const User *u = users_get(users_current());
	char v[160], a[24];
	ui_text("PLAYING NOW", 14, 10, 0.38f, COL_TEXT_DIM, C2D_AlignLeft);
	pic_draw_user(users_current(), 14, 28, 40);
	ui_text_fit(u ? u->name : "", 64, 30, 0.6f, COL_TEXT, C2D_AlignLeft, BOT_W - 78);
	ui_number(a, sizeof(a), mine.points);
	snprintf(v, sizeof(v), "%s points", a);
	ui_coin(64, 53, 1);
	ui_text(v, 64 + COIN_W + 4, 54, 0.42f, COL_GOLD, C2D_AlignLeft);
	snprintf(v, sizeof(v), "%d unlocked in %d game%s", mine.unlocks, mine.games, mine.games == 1 ? "" : "s");
	ui_kv(86, "Achievements", v);
	ui_text("Completion", 14, 104, 0.42f, COL_TEXT_DIM, C2D_AlignLeft);
	char m[32], b[32];
	snprintf(b, sizeof(b), "%d beaten", mine.beaten);
	snprintf(m, sizeof(m), "%d mastered  \xC2\xB7  ", mine.mastered);
	ui_text(b, BOT_W - 14, 104, 0.42f, COL_SILVER, C2D_AlignRight);
	ui_text(m, BOT_W - 14 - ui_text_width(b, 0.42f), 104, 0.42f, COL_GOLD, C2D_AlignRight);
	ui_kv(122, "Latest", latest[0] ? latest : "Nothing yet");
	ui_kv(140, "Last played", last_game >= 0 ? all->g[last_game].name : "Nothing yet");
	if (status && *status) ui_text_fit(status, BOT_W / 2, 170, 0.38f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	make_chips();
	ui_chips(chips, nchips);
}

void home_draw_bottom(const char *status)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	if (on_user) {
		draw_user_bottom(status);
		return;
	}
	int p = chosen;
	char up[24];
	snprintf(up, sizeof(up), "%s", caps_names[p]);
	ui_text(up, 14, 10, 0.38f, COL_TEXT_DIM, C2D_AlignLeft);
	char n[24];
	snprintf(n, sizeof(n), "%d game%s", counts[p], counts[p] == 1 ? "" : "s");
	ui_text(n, 14, 26, 0.6f, COL_TEXT, C2D_AlignLeft);
	ui_text("LAST PLAYED", 14, 52, 0.36f, COL_TEXT_FAINT, C2D_AlignLeft);
	if (last[p] >= 0) {
		Game *g = &all->g[last[p]];
		const C2D_Image *img = art_front(g, last[p]);
		float h = 36, w = h * cover_aspect(g, img);
		if (w > 44) { w = 44; h = 44 / cover_aspect(g, img); }
		cover_draw(g, last[p], img, 14, 66, w, h, 1.0f);
		ui_text_fit(g->name, 64, 68, 0.47f, COL_TEXT, C2D_AlignLeft, BOT_W - 78);
		time_t t = g->last_played;
		char when[64], d[24];
		strftime(d, sizeof(d), "%d %b %Y", localtime(&t));
		snprintf(when, sizeof(when), "%s  \xC2\xB7  played %u time%s", d, g->plays, g->plays == 1 ? "" : "s");
		ui_text(when, 64, 86, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft);
	} else {
		ui_text("Nothing yet", 14, 68, 0.45f, COL_TEXT_FAINT, C2D_AlignLeft);
	}
	char v[64];
	float y = 114;
	if (p != PLAT_3DS) {
		// "128 unlocked  ·  (coin) 1,377"
		ui_text("Achievements", 14, y, 0.42f, COL_TEXT_DIM, C2D_AlignLeft);
		char pts[24];
		ui_number(pts, sizeof(pts), points[p]);
		float left = ui_points_right(BOT_W - 14, y, pts, 0.42f, COL_GOLD);
		snprintf(v, sizeof(v), "%d unlocked  \xC2\xB7", unlocked[p]);
		ui_text(v, left - 6, y, 0.42f, COL_TEXT, C2D_AlignRight);
		y += 18;
		// "1 mastered  ·  2 beaten", in gold and silver
		ui_text("Completion", 14, y, 0.42f, COL_TEXT_DIM, C2D_AlignLeft);
		char m[32], b[32];
		snprintf(b, sizeof(b), "%d beaten", beaten[p]);
		snprintf(m, sizeof(m), "%d mastered  \xC2\xB7  ", mastered[p]);
		ui_text(b, BOT_W - 14, y, 0.42f, COL_SILVER, C2D_AlignRight);
		ui_text(m, BOT_W - 14 - ui_text_width(b, 0.42f), y, 0.42f, COL_GOLD, C2D_AlignRight);
		y += 18;
	}
	snprintf(v, sizeof(v), "%d game%s", favs[p], favs[p] == 1 ? "" : "s");
	ui_kv(y, "Favourites", v);
	if (status && *status) ui_text_fit(status, BOT_W / 2, 170, 0.38f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	make_chips();
	ui_chips(chips, nchips);
}
