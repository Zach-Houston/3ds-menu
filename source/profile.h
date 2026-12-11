// The one playing's profile (the canvas's H1-H3): Up on the home screen chooses them, A opens
// this. The top screen: their picture, name, points and four figures, then a list on three
// pages (L/R): Recent (every unlock on every system, newest first), Games (every game with an
// unlock, the latest first) and Systems (each one's share). The touchscreen: the chosen entry
// in full. A the game's achievements view, X plays it (Games), START Options (picture, rename,
// passcode, switch user), B back home. Read from the user's ra/unlocks.txt and the sets'
// .txt and .bdg files (ra.h) when entered.
#pragma once
#include "carousel.h"
#include "games.h"

void profile_init(GameList *games);
void profile_enter(void);   // (again after a game: new unlocks; the page and place are kept)
CarouselAction profile_update(u32 down, u32 repeat, const touchPosition *touch);
CarouselAction profile_do(int act); // its Options' ACT_U_RENAME, ACT_U_CODE
Game *profile_game(void);   // the chosen entry's game, or NULL (Systems, or not on the card)
void profile_frame(void);   // after C3D_FrameBegin: a few badges read
void profile_draw_top(void);
void profile_draw_bottom(const char *status);
// "<title>  ·  <game>" of the user's latest unlock ("" when none), for the home screen.
void profile_latest(int user, char *out, size_t size);
