// What the menu knows about each game beyond the scan, for the pages and Sort & Filter:
// * how often and when the user playing started it from here (their plays.txt: "<key>\t<count>\t
//   <unix>"; users.h says where each user's files are),
// * the user's favourites (their favorites.txt, a key a line),
// * its region and languages, from the ROM name's tags or the 3DS product code.
// Plus the menu's own state between runs (MENU_DIR/state.txt, "key=value" lines): the user and
// system, each system's page, sort, filters and game, whether a game was just started from it.
// A game's key: the ROM name (DS) or "tid:<title id>" (3DS).
#pragma once
#include "games.h"

enum { REG_ANY, REG_USA, REG_EUROPE, REG_JAPAN, REG_OTHER, REG_COUNT };
enum { LANG_ANY, LANG_ENGLISH, LANG_JAPANESE, LANG_COUNT };

void lib_state_load(void);        // first thing: the saved state (whose session it was, the systems' settings)
void lib_load(GameList *games);   // after the scan: region, language, and MENU_DIR/gameinfo.txt
// gameinfo.txt's genres ("RPG", "Puzzle"...), numbered in the order the file has them (32 at most)
int lib_genre_count(void);
const char *lib_genre(int id);
void lib_user(GameList *games);   // the user playing's plays and favourites (again after a switch)
void lib_played(Game *g);         // just before a launch: one more play, now (saved at once)
void lib_toggle_fav(Game *g);     // saved at once
void lib_key(const Game *g, char *out, size_t size);
Game *lib_find(const char *key);  // NULL: not on the card now

// The saved state (read by lib_load, written by lib_save_state).
int lib_get(const char *key, int def);
void lib_set(const char *key, int value);
const char *lib_get_str(const char *key);   // "" when not set
void lib_set_str(const char *key, const char *value);
void lib_save_state(void);
