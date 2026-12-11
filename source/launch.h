// Starting a game: installed 3DS titles directly, DS ROMs through TWiLight Menu++.
#pragma once
#include "games.h"

// Prepares the jump. On success returns true: the caller leaves its main loop and exits
// normally, and the system starts the game. On failure writes a short reason into err.
bool launch_game(const Game *g, char *err, size_t err_size);

// Puts back the TWiLight Menu++ settings the last DS launch changed. Call at start-up.
void launch_restore(void);
