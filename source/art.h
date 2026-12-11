// Box art on the GPU: fronts, backs, spines and cartridges, each kind read from its own pack
// file on the SD card by a background thread, plus 3DS titles' own icons.
//
// A pack (MENU_DIR "/box/<kind>.pak", written by tools/boxtool) is one file instead of
// thousands: opening a file in a big FAT folder means searching the whole folder, which took
// longer than a frame. Format (little-endian):
//   0   char[4] "MPK1"
//   4   u32 entry count
//   8   u32[2] zero
//   16  entries, sorted by hash: u64 FNV-1a 64 hash of the ROM's file name without ".nds"
//       (UTF-8), u32 offset of its texture in the pack, u32 size
//   ... textures, each one a .tex:
//   0   char[4] "MTX1"
//   4   u16 texture width, u16 texture height (powers of two)
//   8   u16 image width,   u16 image height   (the part of the texture the image fills, top-left)
//   12  u8 format (0 = RGB565, 1 = RGBA8), u8[3] zero
//   16  pixels exactly as the GPU wants them (8x8 tiles in Morton order, image top first)
// Sizes per kind (art.c's `kinds`, boxtool's KINDS; change them together):
//   front.pak 256x128 RGB565, back.pak 256x128 RGB565, spine.pak 32x256 RGB565,
//   cart.pak 128x128 RGBA8 (the cartridge picture has a transparent background), and for GBA
//   games gbacart.pak 256x128 RGBA8 (their cartridges are landscape: 1000x574 -> 223x128);
//   ART_CART stands for either, by the game's system.
#pragma once
#include <citro2d.h>
#include "games.h"

void art_init(void);
void art_exit(void);
// After games_scan: finds each game's art in the packs (art_none marks what isn't there).
void art_index(GameList *games);
void art_frame(void); // once per frame, before any art_want

// Ask for game i's art of one kind. Call each frame for the art that will soon be needed,
// nearest first: the first ones not yet loaded are queued for the loader thread. Art not
// asked for (or drawn) in a frame may be dropped to make room.
// Call after C3D_FrameBegin: a texture reused here must no longer be in use by the GPU.
void art_want_kind(ArtKind k, Game *g, int i);
// Game i's art if it's loaded, else NULL (draw a stand-in).
const C2D_Image *art_get(ArtKind k, Game *g, int i);
static inline bool art_has(ArtKind k, const Game *g) { return !(g->art_none & (1 << k)); }

static inline void art_want(Game *g, int i) { art_want_kind(ART_FRONT, g, i); }
static inline const C2D_Image *art_front(Game *g, int i) { return art_get(ART_FRONT, g, i); }

// A 3DS title's 48x48 icon, or NULL.
const C2D_Image *art_icon(Game *g, int i);
