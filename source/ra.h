// Achievements on DS and GBA games (devdocs/achievements.md): RetroAchievements sets checked
// while the game runs, by a module our nds-bootstrap fork runs on the DS's ARM7 (ra/dsmod) or,
// for a GBA game, by the menu itself (gba.c), and kept on the SD card only (nothing is sent to
// RetroAchievements).
//
// tools/ratool writes MENU_DIR/ra/<ROM name>.txt (the set), .lean (compiled for the module) and
// .bdg (the badges). Before a DS game with a set starts, ra_prepare() writes sd:/NDSRA.BIN (the
// module, the set, what's already unlocked: ractl.h); the module writes its unlocks back into it.
// At the next start ra_start() moves them into MENU_DIR/ra/unlocks.txt ("<ROM>\t<id>\t<time>"
// lines) and deletes the file.
#pragma once
#include "games.h"
#include <citro2d.h>

void ra_start(int launcher);    // first thing at start-up (before the scan): the last session's unlocks, into the log of the user who started it (users.h)
void ra_set_user(int user);     // the user playing's unlocks from now on
void ra_index(GameList *games); // each DS and GBA game's set size and points (MENU_DIR/ra/index.txt) and the user's: unlocks, points, beaten, mastered
// A user's achievements on every system: from their unlocks.txt (games: those with an unlock).
typedef struct { int unlocks, points, games, mastered, beaten; } RaTotals;
void ra_user_totals(int user, RaTotals *t);
u32 ra_unlock_changes(void);    // goes up with each unlock recorded this run (a DS game's, a GBA's)
const char *ra_news(void);      // what ra_start() found, for the status line once (or NULL)
bool ra_prepare(const Game *g); // before a DS launch: true when achievements are on (use the fork)
bool ra_fork_installed(void);   // sd:/_nds/nds-bootstrap-nightly.nds is our fork (its banner says so)
// While a GBA game runs (gba.c): the user playing has it already; an unlock as it happens, into
// their unlocks.txt and the open set (false: they had it).
bool ra_has_unlock(const Game *g, u32 id);
bool ra_add_unlock(const Game *g, u32 id);

typedef struct {
	u32 id;
	u16 points;
	char title[80];
	char desc[200];
	u32 when;                   // Unix time it was unlocked; 0: locked
	u8 skip;                    // not checked (tools/ratool's "skip" lines): 1 memory the checker can't see (the DS's ARM9's, past the GBA's map), 2 no room, 3 not parsed
	u8 type;                    // RA's type: 0 none, RA_PROGRESSION, RA_WIN, RA_MISSABLE
} RaAch;
enum { RA_PROGRESSION = 1, RA_WIN, RA_MISSABLE };

// The box view's game's set: its achievements in the set's order.
bool ra_open(const Game *g);    // false: no set
bool ra_is_open(const Game *g); // that game's set is the one open
void ra_close(void);            // once nothing of it is drawn
int ra_count(void);
int ra_unlocked(void);
int ra_points(void);
int ra_points_got(void);
const RaAch *ra_ach(int i);
int ra_find(u32 id);            // the open set's index of an achievement, or -1
const C2D_Image *ra_badge(int i, bool locked); // NULL until it's read (ra_frame reads a few a frame)
void ra_frame(void);            // after C3D_FrameBegin
