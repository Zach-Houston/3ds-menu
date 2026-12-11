#include "menu.h"
#include "ui.h"
#include <stdio.h>

#define ROW_Y 26
#define ROW_H 18
#define ROW_STEP 20

static char title[96];
static MenuItem items[MENU_MAX];
static int count, sel;
static bool active;

void menu_open(const char *t, const MenuItem *it, int n)
{
	snprintf(title, sizeof(title), "%s", t);
	count = n < MENU_MAX ? n : MENU_MAX;
	for (int i = 0; i < count; i++) items[i] = it[i];
	sel = 0;
	while (sel < count - 1 && !items[sel].enabled) sel++;
	active = count > 0;
}

bool menu_active(void) { return active; }

static const Chip chips[] = {
	{"A", "Choose", KEY_A, true},
	{"\xE2\x86\x91\xE2\x86\x93", "Move", 0, false},
	{"B", "Close", KEY_B, false},
};

int menu_update(u32 down, u32 repeat, const touchPosition *touch)
{
	if (!active) return -1;
	down |= ui_chips_touch(chips, 3, down, touch);
	if (down & (KEY_B | KEY_START)) {
		active = false;
		return -1;
	}
	if (repeat & KEY_UP) sel = (sel + count - 1) % count;
	if (repeat & KEY_DOWN) sel = (sel + 1) % count;
	if ((down & KEY_TOUCH) && touch->py >= ROW_Y && touch->py < ROW_Y + count * ROW_STEP && touch->px >= 10 && touch->px < 310) {
		sel = (touch->py - ROW_Y) / ROW_STEP;
		down |= KEY_A;
	}
	if ((down & KEY_A) && items[sel].enabled) {
		active = false;
		return items[sel].action;
	}
	return -1;
}

void menu_draw_bottom(void)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	ui_text_fit(title, 14, 9, 0.38f, COL_TEXT_DIM, C2D_AlignLeft, BOT_W - 28);
	for (int i = 0; i < count; i++) {
		float y = ROW_Y + i * ROW_STEP;
		if (i == sel) {
			ui_round_rect(10, y, 300, ROW_H, 6, COL_ACCENT);
			ui_round_rect(11, y + 1, 298, ROW_H - 2, 5, COL_BUTTON_LINE);
		}
		u32 ink = !items[i].enabled ? C2D_Color32(0x5d, 0x6a, 0x88, 0xff) : i == sel ? COL_TEXT : COL_TEXT_SOFT;
		ui_text(items[i].label, 20, y + 3, 0.42f, ink, C2D_AlignLeft);
		if (items[i].key)
			ui_key(items[i].key, 304 - ui_key_width(items[i].key), y, ROW_H, ink, i == sel ? COL_BUTTON_LINE : COL_BG_BOT);
	}
	ui_chips(chips, 3);
}

void menu_dim_top(void)
{
	ui_rect(0, 0, TOP_W, TOP_H, C2D_Color32(5, 7, 11, 115));
}
