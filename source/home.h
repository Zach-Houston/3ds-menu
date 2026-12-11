// The home screen (devdocs/README.md "Home screen", the redesign's D1): a tile per system on top,
// each with its last played boxes; the touchscreen tells about the chosen system (games, the
// last played, the user's achievements, mastered games, favourites). A opens it, B goes back to
// "Who's playing?" (userscr.h), START: Options (Open, Switch user, Leave the menu).
#pragma once
#include "carousel.h"

void home_init(GameList *games);
void home_enter(void);          // the tiles' boxes again (after a game or a user switch)
int home_platform(void);        // the chosen system
CarouselAction home_update(u32 down, u32 repeat, const touchPosition *touch);
void home_draw_top(void);
void home_draw_bottom(const char *status);
