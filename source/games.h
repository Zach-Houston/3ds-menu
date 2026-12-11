// The game list: installed 3DS titles (SD card and game card), DS and GBA ROM files.
#pragma once
#include <3ds.h>

#define MENU_DIR "sdmc:/3ds/menu"

typedef enum { PLAT_3DS = 0, PLAT_DS, PLAT_GBA, PLAT_COUNT } Platform;

// Art from the EmuMovies sets, one pack each (art.h).
typedef enum { ART_FRONT, ART_BACK, ART_SPINE, ART_CART, ART_KINDS } ArtKind;

typedef struct {
	char name[96];      // display name (No-Intro tags removed for ROMs)
	char stem[160];     // art key: the ROM's file name without ".nds"/".gba"; the product code for 3DS titles
	char path[256];     // DS, GBA: full sdmc path of the ROM
	char code[16];      // product code (CTR-P-XXXX) or DS/GBA game code (4 chars)
	u64 tid;            // 3DS: title ID
	FS_MediaType media; // 3DS: where it's installed
	u8 plat;
	u8 art_none;        // bit per ArtKind: none in its pack (or a broken one)
	u8 manual;          // has MENU_DIR/box/manual/<stem>.man (manual.c)
	u8 zoom;            // has MENU_DIR/box/zoom/<stem>.zm: the box's art at full size
	u8 code_read;       // DS, GBA: the game code has been read from the ROM (only when shown)
	u8 ra;              // DS, GBA: has MENU_DIR/ra/<stem>.lean: an achievement set (ra.h)
	u8 region;          // REG_* (library.h), from the name's tags or the product code
	u8 lang;            // bits 1 << LANG_*
	u8 fav;             // the user playing's favourite (library.h)
	u16 plays;          // started from the menu by the user playing
	u32 last_played;    // Unix time, 0: never
	u16 ach_total, ach_got; // DS, GBA: the set's size and the user's unlocks (ra.h ra_index)
	u16 pts_total, pts_got; // its points, and the user's
	u8 beaten, mastered;    // RetroAchievements' awards: every progression one and a win condition; everything
	u32 first_at, done_at;  // the user's first and latest unlock in it (Unix time)
	// MENU_DIR/gameinfo.txt (tools/gameinfo, LaunchBox's database; library.h): 0 when unknown
	u8 players;
	u8 rating;          // community rating out of 5, times 10
	u16 year;
	u32 genres;         // bit per genre (lib_genre())
	u32 art_off[ART_KINDS]; // where each is in its pack (art.c)
	u16 *icon;          // 3DS: the SMDH's 48x48 icon (tiled RGB565), or NULL
	u32 color;          // placeholder card colour, from the name
} Game;

typedef struct {
	Game *g;
	int count;
} GameList;

// Scans everything. ROM folders come from MENU_DIR/config.ini ("rom_dir=" lines), or the
// usual TWiLight Menu++ places if there's none.
// The name a game's art, zoom and manual go by (the art packs' hash, box/zoom/<name>.zm,
// box/manual/<name>.man, gameinfo.txt; tools/boxtool's rom_id): the stem, and for a GBA ROM the
// stem with ".gba" (149 DS and GBA ROMs share a name: alike, one system's art went to both).
void game_art_name(const Game *g, char *out, size_t size);
void games_scan(GameList *list);
void games_free(GameList *list);
// DS and GBA ROMs: reads the 4-letter game code from the ROM's header (opening every ROM at
// start-up was slow, so it's read when the game is shown).
void games_read_code(Game *g);
const char *plat_name(int plat);
