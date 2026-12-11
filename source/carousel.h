// The carousel: box art scrolling left/right on the top screen, the chosen game's buttons on
// the touchscreen (the "01 Carousel" mockup). One system at a time (the home screen picks it),
// with SAROO's pages (L/R) and Sort & Filter (START): devdocs/README.md "Pages, sort and filter".
#pragma once
#include <citro2d.h>
#include "games.h"

typedef enum {
	ACT_NONE, ACT_PLAY, ACT_EXIT, ACT_GRID, ACT_BACK, ACT_BOX, ACT_MANUAL, ACT_ZOOM, ACT_ACHIEVEMENTS,
	ACT_SORT,      // open Sort & Filter
	ACT_PLATFORM,  // the home screen: open the chosen system
	ACT_USERS,     // the home screen: the Users screen
	ACT_WHO,       // the home screen: switch user
	ACT_SWITCHED,  // the Users screens: another user is playing now
	ACT_FAV,       // the chosen game in or out of the favourites
	ACT_HOME,      // back to the home screen
	ACT_LEAVE,     // leave the menu (the home screen's Options)
	// the Users screen's Options (userscr.c)
	ACT_U_SWITCH, ACT_U_PICTURE, ACT_U_RENAME, ACT_U_CODE, ACT_U_ADMIN, ACT_U_REMOVE, ACT_U_REMOVE_YES, ACT_U_NEW,
	// the manual reader's Options
	ACT_M_FIRST, ACT_M_FIT,
	ACT_PROFILE,   // the home screen: the one playing's profile (profile.h)
} CarouselAction;

void carousel_init(GameList *games);
void carousel_exit(void);
CarouselAction carousel_update(u32 down, u32 repeat, const touchPosition *touch);
void carousel_draw_top(void);
void carousel_draw_bottom(const char *status);
Game *carousel_selected(void);

// The list shown (the system, page, sort and filters applied) and the chosen game, shared
// with the grid.
int carousel_count(void);
Game *carousel_game(int vi);   // vi: position in the shown list
int carousel_index(int vi);    // that game's index in the full list (art keys)
int carousel_sel(void);
void carousel_set_sel(int vi); // jumps there (no scroll animation)

void carousel_set_platform(int plat);
int carousel_platform(void);
int carousel_platform_count(int plat); // its games, all of them
void carousel_page(int dir);           // L/R
const char *carousel_page_name(void);  // "All Games"...
void carousel_tags(char *out, size_t size); // the sort and filters in use: "Europe · English · Most played", or ""
void carousel_open_sort(void);         // the Sort & Filter panel for this system (pop.h)
void carousel_refilter(void);          // after a favourite or a user switch
void carousel_show_game(const Game *g); // the list built again, standing on g (after a GBA game)
void carousel_save(void);              // the system's page, sort, filters and game into the saved state
void carousel_load(void);              // and back

// A game's box: its cover if loaded (img from art_front), else a card in its colour.
float cover_aspect(const Game *g, const C2D_Image *img); // width / height
void cover_draw(Game *g, int idx, const C2D_Image *img, float x, float y, float w, float h, float alpha);
// A five-pointed star (a favourite), filled.
void draw_star(float cx, float cy, float r, u32 color);
// "About this game" on the touchscreen (the carousel's and the grid's bottom, D2 and D4), above
// the prompts: platform, code, region and language, the user's achievements and plays, what's in
// its box; with_cover: its cover and name at the top left too (the grid's cells are small).
void game_info_draw(Game *g, int idx, bool with_cover);
// A mastered game's box: a gold frame and a star at its corner; a beaten one's: a silver frame.
void award_frame(const Game *g, float x, float y, float w, float h, float scale, float alpha);
// The Options menu (START) for the chosen game; in_grid: from the grid.
void game_options(bool in_grid);
const char *region_label(int region);
