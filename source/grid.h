// The grid: every game's box at once on the top screen, seven to a row, and the highlighted
// game's cover, name and buttons on the touchscreen. Y in the carousel slides it in; Y or B
// slides back. Shares the carousel's list, platform filter and chosen game, so both always
// show the same game. (SAROO's grid.c; devdocs/README.md "Screens".)
#pragma once
#include "carousel.h"

void grid_enter(void); // before sliding in: jump the scroll to the chosen game
CarouselAction grid_update(u32 down, u32 repeat, const touchPosition *touch);
void grid_draw_top(void);
void grid_draw_bottom(const char *status);
