// The Options menu (START, the redesign's D3 and D10): a list of every action for what's chosen,
// on the touchscreen while the top screen stays where it was, dimmed. Up/Down move, A chooses,
// B or START close; a tap on a row chooses it. A dimmed row isn't available.
#pragma once
#include <3ds.h>

typedef struct {
	const char *label;
	const char *key;    // its button, shown at the right ("A", "SELECT"), or NULL
	int action;         // what choosing it returns (a CarouselAction, or the screen's own)
	bool enabled;
} MenuItem;

#define MENU_MAX 8

void menu_open(const char *title, const MenuItem *items, int n);
bool menu_active(void);
int menu_update(u32 down, u32 repeat, const touchPosition *touch); // the chosen action, or -1
void menu_draw_bottom(void);
void menu_dim_top(void);    // over the top screen while it's open
