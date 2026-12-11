// The menu's sound effects (as SAROO's sfx.c, devdocs/README.md "Sounds"): short tones and
// soft noise made at start-up, no sound files. Played through ndsp on channels 1-3 (a GBA game's
// sound is channel 0, gba.c); quiet (about -20 dBFS). Without the DSP firmware
// (sdmc:/3ds/dspfirm.cdc) there are none and nothing else changes.
#pragma once
#include <3ds.h>

enum {
	SFX_MOVE,   // the highlight moved
	SFX_SHELF,  // L/R: another page, system or shelf
	SFX_OK,     // A: chosen, opened, started
	SFX_BACK,   // B: back, closed
	SFX_OPEN,   // START or SELECT: the Options menu, Sort & Filter
	SFX_PAGE,   // the manual's page turned
	SFX_FLIP,   // the box turned over
	SFX_COUNT
};

void sfx_init(void);
void sfx_exit(void);
void sfx_play(int id);

// The sound for this frame's buttons. ctx: what has them (SFX_CTX_*).
enum { SFX_CTX_SCREEN = 0, SFX_CTX_OVERLAY = 1, SFX_CTX_MANUAL = 2, SFX_CTX_BOX = 4 };
void sfx_keys(u32 down, u32 repeat, int ctx);
