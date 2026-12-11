// "Who's playing?" (SAROO's profiles app, devdocs/users.md; the redesign's D9 to D11): the first
// screen with two or more users, and B on the home screen. The users as a carousel of their
// pictures on top, the chosen one's details on the touchscreen. A "That's me" (their passcode
// first, if they have one); START the user's Options (picture, rename, passcode, admin, remove,
// new user); B back to the home screen, once someone is playing. Change picture: a grid of the
// pictures on the card.
#pragma once
#include "carousel.h"

void userscr_enter(bool cold); // true: at start-up, nobody playing yet
CarouselAction userscr_update(u32 down, u32 repeat, const touchPosition *touch); // ACT_SWITCHED, ACT_BACK
CarouselAction userscr_do(int act); // an Options menu choice (ACT_U_*)
void userscr_select(int user);  // after userscr_enter: that user chosen (the profile's Change picture)
void userscr_draw_top(void);
void userscr_draw_bottom(void);
