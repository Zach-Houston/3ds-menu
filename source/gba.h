// GBA games, played inside the menu (devdocs/gba.md): gpSP, libretro's GBA emulator with its
// ARM dynarec, linked in as a static core (gba/build.sh), and the achievements checked here on
// the 3DS's own CPU with the compact engine the DS's module uses (ra/lean.c). Saves and unlocks
// are the user playing's: MENU_DIR/gba/<ROM>.sav for u0, users/<id>/gba/ for the others.
#pragma once
#include <citro2d.h>
#include "games.h"

// Plays g until the player quits: true. False when the system is closing the menu (HOME's
// Close, or a power-off) and the caller should leave its loop too. status gets a line for the
// screen the menu goes back to (an error, or the session's unlocks).
bool gba_play(Game *g, C3D_RenderTarget *top, C3D_RenderTarget *bot, char *status, size_t status_size);
