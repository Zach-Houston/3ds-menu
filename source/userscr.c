#include "userscr.h"
#include "library.h"
#include "menu.h"
#include "pictures.h"
#include "ra.h"
#include "ui.h"
#include "users.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FLOOR_Y 152.0f
#define PIC_COLS 6

static bool cold;       // at start-up: nobody has chosen yet (no B; Options act as the chosen user)
static bool picking;    // choosing a picture (D11)
static int sel;
static float pos;       // the carousel's eased position
static int psel, ptop;  // the picker's highlight and first row shown
static char msg[96];

// each user's facts for the touchscreen, worked out on entering
static struct { int played, favs; char last[96]; u32 last_when; RaTotals ach; } facts[MAX_USERS];

static int count_lines(const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) return 0;
	int n = 0, c;
	while ((c = fgetc(f)) != EOF) n += c == '\n';
	fclose(f);
	return n;
}

static void gather(int i)
{
	char path[160], line[240];
	memset(&facts[i], 0, sizeof(facts[i]));
	ra_user_totals(i, &facts[i].ach); // points, mastered, beaten: every system's
	users_path(i, "favorites.txt", path, sizeof(path), false);
	facts[i].favs = count_lines(path);
	users_path(i, "plays.txt", path, sizeof(path), false);
	FILE *f = fopen(path, "r");
	if (!f) return;
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
		if (!t2) continue;
		*t1 = 0;
		facts[i].played++;
		u32 when = strtoul(t2 + 1, NULL, 10);
		if (when > facts[i].last_when) {
			facts[i].last_when = when;
			Game *g = lib_find(line);
			snprintf(facts[i].last, sizeof(facts[i].last), "%s", g ? g->name : "a game not on the card");
		}
	}
	fclose(f);
}

void userscr_enter(bool c)
{
	cold = c;
	picking = false;
	sel = users_current();
	pos = sel;
	msg[0] = 0;
	for (int i = 0; i < users_count(); i++) gather(i);
}

// Signing in as user i: their passcode if they have one.
static bool sign_in(int i)
{
	const User *u = users_get(i);
	if (!u) return false;
	if (u->code) {
		char code[16] = "", hint[64];
		snprintf(hint, sizeof(hint), "%s's passcode", u->name);
		if (!users_ask_code(hint, code, sizeof(code))) return false;
		if (!users_check_code(i, code)) {
			snprintf(msg, sizeof(msg), "Wrong passcode");
			return false;
		}
	}
	users_set_current(i);
	return true;
}

// What may be done to the chosen user: by the one playing; at start-up (nobody yet), by the chosen
// user themself, who signs in first (userscr_do()).
static int me(void) { return cold ? sel : users_current(); }
static bool me_admin(void) { return users_get(me())->admin; }
static bool can_edit(void) { return me_admin() || sel == me(); }
static bool can_admin(void) { return me_admin() && sel != 0 && sel != me(); }
static bool can_remove(void) { return me_admin() && sel != 0 && sel != me(); }
static bool can_add(void) { return me_admin() && users_count() < MAX_USERS; }

static void options(void)
{
	const User *u = users_get(sel);
	static char sw[48], rm[48], title[64];
	snprintf(sw, sizeof(sw), "Play as %s", u->name);
	snprintf(rm, sizeof(rm), "Remove %s", u->name);
	snprintf(title, sizeof(title), "OPTIONS  \xC2\xB7  %s", u->name);
	MenuItem items[8] = {
		{sw, "A", ACT_U_SWITCH, true},
		{"Change picture", NULL, ACT_U_PICTURE, can_edit()},
		{"Rename", NULL, ACT_U_RENAME, can_edit()},
		{u->code ? "Clear the passcode" : "Set a passcode", NULL, ACT_U_CODE, can_edit()},
		{u->admin ? "No longer an admin" : "Make an admin", "admin", ACT_U_ADMIN, can_admin()},
		{rm, "admin", ACT_U_REMOVE, can_remove()},
		{"New user", "admin", ACT_U_NEW, can_add()},
		{"Back", "B", ACT_BACK, true},
	};
	menu_open(title, items, 8);
}

void userscr_select(int user)
{
	if (user < 0 || user >= users_count()) return;
	sel = user;
	pos = sel;
}

CarouselAction userscr_do(int act)
{
	const User *u = users_get(sel);
	char text[40] = "";
	// At start-up, changing a user's profile is done as that user: signed in first.
	if (cold && act != ACT_U_SWITCH) {
		if (!sign_in(sel)) return ACT_NONE;
		cold = false;
	}
	switch (act) {
	case ACT_U_SWITCH: // the one already playing carries on without their passcode again
		if ((!cold && sel == users_current()) || sign_in(sel)) return ACT_SWITCHED;
		break;
	case ACT_U_PICTURE:
		pic_scan();
		picking = true;
		psel = ptop = 0;
		for (int i = 0; i < pic_count(); i++)
			if (!strcmp(pic_name(i), u->pic)) psel = i;
		break;
	case ACT_U_RENAME:
		if (users_ask_text("Name", u->name, text, sizeof(text))) {
			users_rename(sel, text);
			users_save();
		}
		break;
	case ACT_U_CODE:
		if (u->code) {
			users_set_code(sel, "");
			users_save();
			snprintf(msg, sizeof(msg), "%s has no passcode now", u->name);
		} else if (users_ask_code("New passcode (numbers)", text, sizeof(text))) {
			users_set_code(sel, text);
			users_save();
			snprintf(msg, sizeof(msg), "Passcode set for %s", u->name);
		}
		break;
	case ACT_U_ADMIN:
		users_set_admin(sel, !u->admin);
		users_save();
		break;
	case ACT_U_REMOVE: { // asked again first; their files stay on the card
		static char yes[64], title[112];
		snprintf(yes, sizeof(yes), "Yes, remove %s", u->name);
		snprintf(title, sizeof(title), "REMOVE %s? (their files stay on the card)", u->name);
		MenuItem items[2] = {{"No, keep them", "B", ACT_NONE, true}, {yes, NULL, ACT_U_REMOVE_YES, true}};
		menu_open(title, items, 2);
		break;
	}
	case ACT_U_REMOVE_YES:
		snprintf(msg, sizeof(msg), "%s removed (their files stay on the card)", u->name);
		users_remove(sel);
		users_save();
		if (sel >= users_count()) sel = users_count() - 1;
		for (int i = 0; i < users_count(); i++) gather(i);
		break;
	case ACT_U_NEW:
		if (users_ask_text("New user's name", NULL, text, sizeof(text))) {
			int i = users_add(text);
			if (i >= 0) {
				users_save();
				gather(i);
				sel = i;
			}
		}
		break;
	}
	return ACT_NONE;
}

static Chip chips[4];
static int nchips;

static void make_chips(void)
{
	static char sw[48];
	nchips = 0;
	if (picking) {
		chips[nchips++] = (Chip){"A", "Use this picture", KEY_A, true};
		chips[nchips++] = (Chip){"+", "Move", 0, false};
		chips[nchips++] = (Chip){"X", "No picture", KEY_X, false};
		chips[nchips++] = (Chip){"B", "Cancel", KEY_B, false};
		return;
	}
	(void)sw;
	chips[nchips++] = (Chip){"A", "That's me", KEY_A, true};
	chips[nchips++] = (Chip){"\xE2\x86\x90\xE2\x86\x92", "User", KEY_RIGHT, false};
	chips[nchips++] = (Chip){"START", "Options", KEY_START, false};
	if (!cold) chips[nchips++] = (Chip){"B", "Back", KEY_B, false};
}

static CarouselAction picker_update(u32 down, u32 repeat)
{
	int n = pic_count();
	if (down & KEY_B) { picking = false; return ACT_NONE; }
	if (down & KEY_X) {
		users_set_picture(sel, "");
		users_save();
		picking = false;
		return ACT_NONE;
	}
	if (n) {
		if (repeat & KEY_LEFT) psel = (psel + n - 1) % n;
		if (repeat & KEY_RIGHT) psel = (psel + 1) % n;
		if ((repeat & KEY_UP) && psel >= PIC_COLS) psel -= PIC_COLS;
		if ((repeat & KEY_DOWN) && psel + PIC_COLS < n) psel += PIC_COLS;
		int row = psel / PIC_COLS;
		if (row < ptop) ptop = row;
		if (row > ptop + 2) ptop = row - 2;
		if (down & KEY_A) {
			users_set_picture(sel, pic_name(psel));
			users_save();
			picking = false;
		}
	}
	return ACT_NONE;
}

CarouselAction userscr_update(u32 down, u32 repeat, const touchPosition *touch)
{
	make_chips();
	u32 tapped = ui_chips_touch(chips, nchips, down, touch);
	down |= tapped;
	repeat |= tapped;
	if (picking) return picker_update(down, repeat);
	int n = users_count();
	if (repeat & (KEY_LEFT | KEY_CPAD_LEFT)) sel = sel > 0 ? sel - 1 : 0;
	if (repeat & (KEY_RIGHT | KEY_CPAD_RIGHT)) sel = sel < n - 1 ? sel + 1 : n - 1;
	pos += (sel - pos) * 0.25f;
	if (fabsf(sel - pos) < 0.002f) pos = sel;
	if (down & KEY_A) return userscr_do(ACT_U_SWITCH);
	if ((down & KEY_B) && !cold) return ACT_BACK; // the same user carries on
	if (down & KEY_START) {
		options();
		return ACT_NONE;
	}
	return ACT_NONE;
}

// ---- drawing ----

static void draw_picker_top(void)
{
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, TOP_H, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_IN, COL_BG_TOP_IN);
	char head[64], count[16];
	snprintf(head, sizeof(head), "CHOOSE %s'S PICTURE", users_get(sel)->name);
	ui_text_fit(head, 12, 8, 0.45f, COL_TEXT_DIM, C2D_AlignLeft, 300);
	int n = pic_count();
	snprintf(count, sizeof(count), "%d / %d", n ? psel + 1 : 0, n);
	ui_text(count, TOP_W - 12, 8, 0.45f, COL_TEXT_DIM, C2D_AlignRight);
	if (!n) {
		ui_text("No pictures on the card yet", TOP_W / 2, 100, 0.55f, COL_TEXT, C2D_AlignCenter);
		ui_text("tools/avatartool makes them: see the touchscreen", TOP_W / 2, 128, 0.42f, COL_TEXT_DIM, C2D_AlignCenter);
		return;
	}
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < PIC_COLS; c++) {
			int i = (ptop + r) * PIC_COLS + c;
			if (i >= n) break;
			float x = 14 + c * 64, y = 34 + r * 66;
			if (i == psel) ui_round_rect(x - 3, y - 3, 58, 58, 8, COL_ACCENT);
			ui_rect(x, y, 52, 52, COL_BUTTON);
			pic_draw(pic_name(i), x, y, 52);
		}
}

void userscr_draw_top(void)
{
	if (picking) {
		draw_picker_top();
		return;
	}
	C2D_DrawRectangle(0, 0, 0.5f, TOP_W, FLOOR_Y, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_BG_TOP_IN, COL_BG_TOP_IN);
	C2D_DrawRectangle(0, FLOOR_Y, 0.5f, TOP_W, TOP_H - FLOOR_Y, COL_BG_TOP_OUT, COL_BG_TOP_OUT, COL_FLOOR, COL_FLOOR);
	int n = users_count();
	char head[32];
	snprintf(head, sizeof(head), "WHO'S PLAYING?");
	ui_text(head, 12, 8, 0.45f, COL_TEXT_DIM, C2D_AlignLeft);
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	char clock[8];
	snprintf(clock, sizeof(clock), "%02d:%02d", tm->tm_hour, tm->tm_min);
	ui_text(clock, TOP_W - 12, 8, 0.45f, COL_TEXT_DIM, C2D_AlignRight);
	// far ones first, the chosen one last (in front)
	for (int k = 3; k >= 0; k--)
		for (int side = -1; side <= 1; side += 2) {
			if (k == 0 && side == 1) continue;
			int i = (int)floorf(pos + 0.5f) + side * k;
			if (i < 0 || i >= n) continue;
			float d = i - pos, ad = fabsf(d);
			if (ad > 2.6f) continue;
			float size = 104 / (1 + 0.53f * ad), off = 120 * ad - 18 * ad * ad, cx = TOP_W / 2 + (d < 0 ? -off : off);
			float x = cx - size / 2, y = FLOOR_Y - size;
			if (ad < 0.5f) ui_rect(x + 3, y + 6, size, size, C2D_Color32(0, 0, 0, 110));
			pic_draw_user(i, x, y, size);
			if (ad > 0.05f) ui_rect(x, y, size, size, C2D_Color32(12, 15, 24, (u8)(255 * fminf(0.55f, ad * 0.3f))));
			if (!cold && i == users_current()) ui_text("PLAYING", cx, y - 14, 0.34f, COL_ACCENT, C2D_AlignCenter);
		}
	const User *u = users_get(sel);
	ui_text_fit(u->name, TOP_W / 2, FLOOR_Y + 12, 0.65f, COL_TEXT, C2D_AlignCenter, TOP_W - 24);
	// their points under the name, "(coin) 340"
	char pts[24];
	ui_number(pts, sizeof(pts), facts[sel].ach.points);
	float w = COIN_W + 4 + ui_text_width(pts, 0.42f);
	ui_coin(TOP_W / 2 - w / 2, FLOOR_Y + 39, 1);
	ui_text(pts, TOP_W / 2 - w / 2 + COIN_W + 4, FLOOR_Y + 40, 0.42f, COL_GOLD, C2D_AlignLeft);
}

static void draw_picker_bottom(void)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	int n = pic_count();
	if (n) {
		ui_rect(14, 14, 96, 96, COL_BUTTON);
		pic_draw(pic_name(psel), 14, 14, 96);
		ui_text_fit(pic_name(psel), 122, 18, 0.55f, COL_TEXT, C2D_AlignLeft, 184);
	}
	ui_text("/3ds/menu/users/pictures/", n ? 122 : 14, n ? 40 : 18, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft);
	const User *u = users_get(sel);
	char now[64];
	snprintf(now, sizeof(now), u->pic[0] ? "%s's now: %s" : "%s's now: no picture", u->name, u->pic);
	ui_text_fit(now, n ? 122 : 14, n ? 70 : 40, 0.38f, COL_TEXT_DIM, C2D_AlignLeft, n ? 184 : 292);
	ui_text("Your own: run tools/avatartool on a PNG or JPG,", 14, 128, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft);
	ui_text("then copy what it writes into that folder.", 14, 143, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft);
	ui_chips(chips, nchips);
}

void userscr_draw_bottom(void)
{
	make_chips();
	if (picking) {
		draw_picker_bottom();
		return;
	}
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	const User *u = users_get(sel);
	pic_draw_user(sel, 14, 12, 48);
	ui_text_fit(u->name, 72, 16, 0.6f, COL_TEXT, C2D_AlignLeft, BOT_W - 86);
	char line[64];
	snprintf(line, sizeof(line), "%s  \xC2\xB7  %s", u->admin ? "Admin" : "Not an admin", u->code ? "passcode" : "no passcode");
	ui_text(line, 72, 40, 0.38f, COL_TEXT_FAINT, C2D_AlignLeft);
	// three figures, as SAROO's card: points, games mastered, games beaten
	const RaTotals *a = &facts[sel].ach;
	ui_round_rect(14, 62, BOT_W - 28, 46, 8, COL_BUTTON);
	char fig[24];
	ui_number(fig, sizeof(fig), a->points);
	float fw = COIN_W * 1.5f + 5 + ui_text_width(fig, 0.6f);
	ui_coin(62 - fw / 2, 66, 1.5f);
	ui_text(fig, 62 - fw / 2 + COIN_W * 1.5f + 5, 67, 0.6f, COL_GOLD, C2D_AlignLeft);
	ui_text("points", 62, 91, 0.34f, COL_TEXT_FAINT, C2D_AlignCenter);
	snprintf(fig, sizeof(fig), "%d", a->mastered);
	ui_text(fig, 160, 67, 0.6f, COL_TEXT, C2D_AlignCenter);
	ui_text("mastered", 160, 91, 0.34f, COL_TEXT_FAINT, C2D_AlignCenter);
	snprintf(fig, sizeof(fig), "%d", a->beaten > a->mastered ? a->beaten - a->mastered : 0);
	ui_text(fig, 258, 67, 0.6f, COL_TEXT, C2D_AlignCenter);
	ui_text("beaten", 258, 91, 0.34f, COL_TEXT_FAINT, C2D_AlignCenter);
	char v[128];
	snprintf(v, sizeof(v), "%d unlocked in %d game%s", a->unlocks, a->games, a->games == 1 ? "" : "s");
	ui_kv(116, "Achievements", v);
	if (facts[sel].played) {
		time_t t = facts[sel].last_when;
		char d[16];
		strftime(d, sizeof(d), "%d %b", localtime(&t));
		snprintf(v, sizeof(v), "%d game%s, last %.60s (%s)", facts[sel].played, facts[sel].played == 1 ? "" : "s", facts[sel].last, d);
	} else {
		snprintf(v, sizeof(v), "Nothing yet");
	}
	ui_kv(134, "Played", v);
	snprintf(v, sizeof(v), "%d game%s", facts[sel].favs, facts[sel].favs == 1 ? "" : "s");
	ui_kv(152, "Favourites", v);
	if (msg[0]) ui_text_fit(msg, BOT_W / 2, 170, 0.4f, COL_ACCENT, C2D_AlignCenter, BOT_W - 20);
	ui_chips(chips, nchips);
}
