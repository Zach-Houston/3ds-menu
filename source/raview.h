// A game's achievements on a screen of their own (devdocs/achievements.md, "The achievements
// view"): SAROO's game screen, a list with the facts on every row, here on the top screen, and
// the highlighted one in full on the touchscreen. From the carousel's Achievements button,
// SELECT in the carousel, the grid and the box view, or the box view's details card.
#pragma once
#include "carousel.h"
#include "games.h"

bool raview_enter(Game *g);  // false: no set
CarouselAction raview_update(u32 down, u32 repeat, const touchPosition *touch); // ACT_BACK, ACT_PLAY
void raview_leave(void);     // once the GPU is done with the last frame (after C3D_FrameBegin)
void raview_open_sort(void); // the Sort panel (pop.h), for ACT_SORT
void raview_draw_top(void);
void raview_draw_bottom(const char *status);
