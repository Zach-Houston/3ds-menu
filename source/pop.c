#include "pop.h"
#include "ui.h"
#include <stdio.h>

#define ROW_Y 28
#define ROW_H 28
#define ROW_STEP 32

static const char *title;
static PopRow rows[POP_ROWS];
static int nrows, sel;
static bool active;
static void (*on_change)(void);

void pop_open(const char *t, const PopRow *r, int n, void (*changed)(void))
{
	title = t;
	nrows = n < POP_ROWS ? n : POP_ROWS;
	for (int i = 0; i < nrows; i++) rows[i] = r[i];
	sel = 0;
	on_change = changed;
	active = true;
}

bool pop_active(void) { return active; }

static void step(int row, int dir)
{
	PopRow *r = &rows[row];
	*r->value = (*r->value + dir + r->count) % r->count;
	if (on_change) on_change();
}

static void clear_all(void)
{
	for (int i = 0; i < nrows; i++) *rows[i].value = 0;
	if (on_change) on_change();
}

static const Chip chips[] = {
	{"\xE2\x86\x90\xE2\x86\x92", "Change", 0, true},
	{"\xE2\x86\x91\xE2\x86\x93", "Row", 0, false},
	{"Y", "Clear all", KEY_Y, false},
	{"B", "Done", KEY_B, false},
};

void pop_update(u32 down, u32 repeat, const touchPosition *touch)
{
	if (!active) return;
	down |= ui_chips_touch(chips, 4, down, touch);
	if (down & (KEY_B | KEY_SELECT | KEY_START)) { active = false; return; }
	if (down & KEY_Y) clear_all();
	if (repeat & KEY_UP) sel = (sel + nrows - 1) % nrows;
	if (repeat & KEY_DOWN) sel = (sel + 1) % nrows;
	if (repeat & KEY_LEFT) step(sel, -1);
	if (repeat & (KEY_RIGHT | KEY_A)) step(sel, 1);
	// a tap on a row: its left half back, its right half on
	if ((down & KEY_TOUCH) && touch->py < CHIPS_Y)
		for (int i = 0; i < nrows; i++) {
			int y = ROW_Y + i * ROW_STEP;
			if (touch->px < 14 || touch->px >= 306 || touch->py < y || touch->py >= y + ROW_H) continue;
			sel = i;
			step(i, touch->px < 160 ? -1 : 1);
		}
}

void pop_draw_bottom(void)
{
	ui_rect(0, 0, BOT_W, BOT_H, COL_BG_BOT);
	ui_text(title, 14, 10, 0.38f, COL_TEXT_DIM, C2D_AlignLeft);
	for (int i = 0; i < nrows; i++) {
		int y = ROW_Y + i * ROW_STEP;
		bool on = i == sel;
		ui_round_rect(14, y, 292, ROW_H, 8, on ? COL_ACCENT : COL_BUTTON_LINE);
		ui_round_rect(15, y + 1, 290, ROW_H - 2, 7, on ? COL_BUTTON_LINE : COL_BUTTON);
		ui_text(rows[i].name, 24, y + 7, 0.45f, on ? COL_TEXT : COL_TEXT_SOFT, C2D_AlignLeft);
		char v[64];
		snprintf(v, sizeof(v), "\xE2\x86\x90  %s  \xE2\x86\x92", rows[i].values[*rows[i].value]);
		ui_text(v, 296, y + 7, 0.45f, *rows[i].value ? COL_ACCENT : COL_TEXT_DIM, C2D_AlignRight);
	}
	ui_chips(chips, 4);
}
