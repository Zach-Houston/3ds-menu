// The manual reader (mockup C7): the sheet you're on, zoomed, on the top screen; the whole
// sheet on the touchscreen with a box you drag to move the view; L/R zoom; Left/Right turn.
//
// A manual is MENU_DIR "/box/manual/<letter>/<art name>.man" (the letter: the name's first, a
// subfolder each: manual.c BUCKETS; the art name: games.h game_art_name()) (tools/boxtool
// --manuals), made from EmuMovies' scanned PDF manuals: each PDF page is a sheet (the cover
// alone, or a two-page spread) stored as a baseline JPEG, at about 1.72 px per point (a
// spread is 1024x512: small print about 12 px tall). Little-endian:
//   0   char[4] "MMN1"
//   4   u16 sheets, u16 pages (a spread counts two)
//   8   u32[2] zero
//   16  per sheet, 16 bytes: u32 offset of its JPEG in the file, u32 size, u16 width,
//       u16 height (at most 1024 each), u8 pages (1 or 2), u8 kind (0 for a manual's sheets;
//       a zoom file's: 1 front, 2 back, 3 cartridge), u8[2] zero
//   ... the JPEGs
// A thread below the main one's priority decodes a sheet (libjpeg-turbo, straight to RGB565)
// in the time the main thread waits for the next frame, makes the smaller mipmap levels for
// the overview, and tiles them into the texture; the next sheet is read ahead.
#pragma once
#include "carousel.h"

void manual_index(GameList *games); // after games_scan: sets g->manual, g->zoom and g->ra (an achievement set)
bool manual_open(Game *g);          // false if its file can't be read
// The box's front, back and cartridge at full size (MENU_DIR "/box/zoom/<ROM>.zm", boxtool
// --zoom: the same format, a sheet each, kind in byte 13 of its entry), opened on kind.
enum { SHEET_PAGE, SHEET_FRONT, SHEET_BACK, SHEET_CART };
bool manual_open_zoom(Game *g, int kind);
const char *manual_open_error(void); // why the last manual_open/manual_open_zoom failed ("" if it didn't)
CarouselAction manual_update(u32 down, u32 repeat, const touchPosition *touch); // ACT_BACK: B
void manual_option(int act); // its Options menu's ACT_M_FIRST, ACT_M_FIT
void manual_close(void);            // after ACT_BACK: frees the textures and the thread
void manual_draw_top(void);
void manual_draw_bottom(const char *status);

// The booklet's front cover for the box view's Inside stop: the first sheet decoded small in
// the background (the right half of a spread: back cover, front cover; the left half for a
// Japanese booklet, bound on the other side).
void manual_cover_start(Game *g); // no-op without a manual
const C2D_Image *manual_cover(void); // NULL until it's ready (call after C3D_FrameBegin)
void manual_cover_free(void);     // once it's no longer drawn
