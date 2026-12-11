// The open box view (mockup C1): the chosen game's case on the top screen, turning in
// perspective; Left/Right or the touch buttons go between its stops: Front, Back, Inside (the
// case open, the cartridge in its tray) and Cart. "What's in the box" beside it. X or the Open
// box button in the carousel or the grid; B goes back. (SAROO's boxview.c, much simplified.)
#pragma once
#include "carousel.h"

void box_enter(void); // the carousel's or grid's chosen game
CarouselAction box_update(u32 down, u32 repeat, const touchPosition *touch); // ACT_BACK once closed
void box_draw_top(void);
void box_draw_bottom(const char *status);
int box_zoom_kind(void); // for ACT_ZOOM (Y): the sheet that goes with the stop (SHEET_* in manual.h)
