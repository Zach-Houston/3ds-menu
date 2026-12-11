// The Sort & Filter panel (SELECT; SAROO's grid pop-up, devdocs/README.md "Pages, sort and
// filter"; the redesign's D5): on the touchscreen, over the screen's own bottom, while the top
// screen keeps showing the list as it changes. A row a setting; Up/Down pick a row, Left/Right
// (or a tap on its halves) change it at once; Y clears all; B or SELECT close it.
#pragma once
#include <3ds.h>

typedef struct {
	const char *name;
	const char *const *values;
	int count;
	int *value;
} PopRow;

#define POP_ROWS 4

void pop_open(const char *title, const PopRow *rows, int n, void (*changed)(void));
bool pop_active(void);
void pop_update(u32 down, u32 repeat, const touchPosition *touch);
void pop_draw_bottom(void);
