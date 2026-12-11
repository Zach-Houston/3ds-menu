# GBA games

GBA games are played inside the menu: no other program starts, the menu waits while the game
runs and comes back to the box or carousel it was started from. The emulator is gpSP
(libretro's, with its ARM dynarec), linked into `menu.3dsx` as a static libretro core; the
achievements are checked by the menu itself with the compact engine the DS's module uses
([achievements.md](achievements.md)). The screens are the canvas's F1 to F4 (redesign page).

## Why this way

* **Offline, local achievements**, as for the DS: RetroArch's achievements need a login and the
  internet, and send unlocks to RetroAchievements (this project never does). Running the core
  ourselves, the menu sees the GBA's memory every frame and keeps unlocks in each user's
  `unlocks.txt`, beside the DS ones (one points total per user).
* **Inside the menu, not chainloaded**: the user playing's saves and unlocks need no hand-over
  file, nothing to restore afterwards, and the menu's look carries into the game (the
  touchscreen, the Options menu, the achievements view over the paused game).
* **gpSP**, not mGBA: the only GBA core fast enough for an Old 3DS (its dynarec turns ARM7TDMI
  code into ARM11 code). mGBA's interpreter runs most games well below full speed on an Old 3DS.

## The pieces

| | |
|---|---|
| `gba/build.sh` | Clones gpSP into `~/src/gpsp` (WSL), checks out the pinned commit (`GPSP_COMMIT`), builds `make platform=ctr` and copies `gpsp_libretro_ctr.a` to `out/gba/lib/libgpsp.a`, `libretro.h` to `out/gba/include`. `build_wsl.sh` runs it; it does nothing once that commit is built. Nothing of gpSP is kept in this repository. |
| `source/gba.c/.h` | The frontend: `gba_play()` runs a game to the end. |
| `source/ra_lean.c`, `ra_eval.c` | `ra/lean.c` and `ra/rc_eval.c` built into the menu (the same files as the DS module's). |
| `tools/ratool`, `tools/ralean --gba` | The sets: RA console 5, MD5 of the whole ROM; ralean drops achievements reading past RA's GBA map ($58000) and allows a 1 MB set. |

## Memory

An Old 3DS gives a Homebrew Launcher program about 64 MB. libctru normally keeps at most 24 MB
of ordinary heap and makes the rest linear (GPU/DSP) memory; `main.c` sets
`__ctru_linear_heap_size` to 20 MB instead, leaving about 40 MB of heap. While a game runs:

* gpSP's translation caches, 10.5 MB, mapped at a fixed address just below `0x02000000` (in
  branch range of its own code, which starts at `0x00100000`; the menu ends near `0x003DC000`);
* the ROM in 1 MB blocks: `retro_init()` takes blocks until `malloc` fails, so `gba.c` holds
  2 MB (`HEAP_KEEP`) across it and frees it after. A ROM bigger than the blocks it got is paged
  from the SD card (gpSP's `load_gamepak_page`), with a stutter at each page;
* the set's compact form (at most 1 MB, `LEAN_HEAP`), two 128 KB save copies, two 256x256
  frame textures and the sound buffers (linear).

The menu's own textures (the art caches, about 4 MB) stay; the manual's are freed before.

## The dynarec's caches

gpSP's `retro_init()` maps heap memory at the caches' address with `svcControlProcessMemory`,
if `__ctr_svchax` is set; it flushes the CPU caches with Rosalina's or `svcBackdoor`. Luma3DS
lets Homebrew Launcher programs make these calls. `can_map()` maps and unmaps one page there
first, and `gba_play()` checks there's room for the caches; if either fails, `gpsp_drc` is
"disabled" and the core's interpreter runs (too slow for most games on an Old 3DS, but no
crash). `gba/last.txt` says which.

## A session (`gba_play`)

1. The set (`ra_open`, the `.lean` loaded, the user's unlocks disabled), the textures, the save
   buffer; then the core: callbacks, `retro_init()`, `retro_load_game()` with the ROM's path.
2. The save: `MENU_DIR/gba/<ROM>.sav` (user u0) or `users/<id>/gba/<ROM>.sav`, read into the
   core's save RAM (128 KB; a smaller file from another emulator fills the start). The first
   user's first time with a game, when the menu has no save of it yet: another emulator's
   `<ROM>.sav` beside the ROM is read instead (never written: the menu's copy carries on).
3. Each frame: the buttons (A, B, L, R, START, SELECT, D-pad and Circle Pad; X pauses),
   `retro_run()`, the engine on the GBA's memory (`peek`: $0 IWRAM, $8000 EWRAM, $48000 save
   RAM), every 30 frames a look at the save, then the frame drawn.
4. X: the Options menu (Resume, Achievements, Screen, Save and quit). Achievements opens the
   achievements view (`raview.c`) over the paused game.
5. Save and quit (or HOME's Close): the save written if it changed, the core unloaded, the
   caches unmapped, `gba/last.txt` written; back in the menu the game's achievements and the
   home screen's figures are counted again.

## The dynarec's cache sync

After translating, gpSP must clean the new code out of the data cache and invalidate it in
the instruction cache. Its 3DS build (`3ds/3ds_utils.c`) cleaned the whole data cache and
invalidated the whole instruction cache, in kernel mode with interrupts off, every time.
`gba/build.sh` (`sync1`) points `platform_cache_sync()` at the menu's
`gpsp_host_cache_sync()` (`gba.c`): with Rosalina it cleans and invalidates just the new
range's lines in kernel mode (`source/cachesync.s`, through `svcCustomBackdoor`, 0x80, the
call gpSP's own sync uses), else, or for a range over 32 KB, gpSP's whole-cache sync. gpSP's
other ARM builds sync by range (`__clear_cache`); its cache resets move the range pointers
back with them, so nothing is left unsynced.

## Pace, picture and sound

* The sound is the clock. A frame runs whenever less than three frames' sound (50 ms,
  `AUDIO_AHEAD`) waits to play; otherwise the loop sleeps 1 ms and looks again. Its picture is
  drawn at the next refresh with `C3D_FrameBegin(0)`, which doesn't wait for the refresh; at
  most one picture a refresh (`C3D_FrameCounter`), and a newer frame replaces one not drawn yet.
  The touchscreen is drawn again only when it changes (each second, a toast); a screen not
  drawn keeps its picture. The paused menus run at the screens' pace (`C3D_FRAME_SYNCDRAW`).
  Before the twenty-seventh build every drawn frame waited for the next refresh: a frame a
  little longer than one refresh cost two, the game fell to about 2/3 speed with 60% of
  frames drawn, and the sound kept running dry (the static the user heard).
* The sound: gpSP at 32,768 Hz, played by ndsp at exactly that (polyphase filtering to the
  DSP's ~32,728 Hz). gpSP's own 32,768 Hz leaves the PSG channels' length/envelope/sweep tick
  at 65,536's (`init_sound()`: notes held twice as long, "very harsh", the first build);
  `gba/build.sh` patches that one line (`PATCHES=tick1`), so the menu needn't mix at 65,536 Hz
  (twice the work; builds 24-26). Channel 0 (the menu's sounds use 1-3, `sfx.c`); each
  emulated frame's sound (~549 stereo frames) is queued as one buffer, eight of them.
  ndsp needs `sdmc:/3ds/dspfirm.cdc` (Luma3DS: Rosalina menu, Miscellaneous options, Dump DSP
  firmware); without it the game runs silent, paced one frame a refresh, and the touchscreen
  says "no sound".
* Frameskip, by the clock (build 30): a frame is due every 1/59.73 s (`due`, `FRAME_TICKS`).
  Early, the loop waits (unless the sound is about to run out); more than half a frame late, or
  the sound short, `buf_status()` tells gpSP's "auto" frameskip an underrun is likely and gpSP
  runs that frame without drawing it, at most `MAX_SKIP` (2) in a row. More than 6 frames
  behind (a stall, the start, after a pause), the clock starts again. Kirby on an Old 3DS
  needs ~19 ms a drawn frame against a GBA frame's 16.7, so some frames go undrawn. The
  touchscreen shows the last second's speed (frames run / 59.73) and the pictures drawn a
  second.
* `gba/last.txt`: `frames`, `drawn`, `skipped` (by gpSP), `underruns` (the sound ran out: a
  click each), `sound_dropped`, and microseconds per frame, average and slowest: `core_us`
  (`retro_run`, with `video_us`, the copy into the texture), `draw_us` (the CPU's part of a
  draw), `wait_us` (waiting for the sound). A GBA frame is 16,742 us: `core_us_avg` near or over
  that means the game itself is too slow for the Old 3DS.
* The frame, usually (`gpu2x`, build 30): the CPU tiles it 1x into a 256x256 texture (two
  neighbouring pixels side by side in a tile: 32-bit copies, tile by tile), and for full
  height the GPU draws it doubled, unfiltered, into a 512x512 texture that is a render target
  (`big`), which is drawn at 0.75 filtered. The CPU writes 77 KB a frame, not 307 KB (3.5 ms on
  an Old 3DS). `rtt_test()` checks at the start which way up the GPU stores what it draws
  (a white bar at the top, read back), and picks `big`'s texture coordinates to match; if it
  can't tell, the CPU doubles as below. `picture` in the log says which.
* The frame, the old way: RGB565, tiled into a 512x512 texture on the CPU already doubled, each GBA pixel a
  2x2 block (its four texels are consecutive in the tiles: one 64-bit store a pixel); two
  textures in turn, so the one the GPU is drawing isn't overwritten. Written tile by tile, each
  tile's 128 bytes in address order (a 4x4 block of GBA pixels, Morton order): row by row, every
  store landing somewhere else, it took 4.8 ms a frame on the Old 3DS (build 27's log).
  * Full height (the default): the doubled frame drawn at 0.75 with linear filtering, 360x240
    ("sharp bilinear": only the seams between pixels are softened; a plain 1.5x stretch of the
    240x160 frame, the first build's, was blurry, the user said).
  * Pixel-perfect: 1x, 240x160 in the middle with black around it, drawn at 0.5 unfiltered.
    The only integer scale there is: 2x (480x320) is bigger than the top screen (400x240).
  `gba.sharp` in `state.txt` (1: pixel-perfect).

## Saves

The core keeps the cartridge's save RAM (SRAM, flash or EEPROM, 128 KB at most) in memory.
`save_check()` compares it with the last look's copy every 30 frames: a change marks it, and
once it has held still for a look it's written (a game writes its save over several frames).
Written as `<ROM>.sav.new`, the old file removed, the new one renamed: a power cut leaves one
or the other, and a `.new` left alone is read at the next start. Always 128 KB.

## Achievements

As the DS's ([achievements.md](achievements.md)), except that the menu runs the engine and
writes each unlock straight into the user's `unlocks.txt` (`ra_add_unlock`, with its points),
so there's no `NDSRA.BIN`. An unlock drops in at the top of the touchscreen for 4.5 seconds
(badge, title, points), then stays below as LATEST; nothing is drawn over the game (the user's
call: the top screen is the game's). The engine's time per frame is in
`gba/last.txt` (`lean_us_max`, `lean_us_avg`).

## Files on the SD card

* `/roms/gba/` (or `/gba/`, or a `rom_dir=` line in `config.ini`): the ROMs (`.gba`).
* `/3ds/menu/gba/`: u0's saves, `last.txt`, and `gba_bios.bin` if you have one (optional:
  gpSP has its own BIOS; a real one helps a few games).
* `/3ds/menu/ra/`: the GBA sets beside the DS ones (`ratool` handles both).
* Art: the EmuMovies GBA sets through `boxtool` (both systems' ROMs and sets in one run, as the
  packs hold every system's art).

## The box (`boxview.c`, the canvas's G1–G4)

A GBA game's box view has the DS's stops, touchscreen and buttons, but its own objects, drawn
with the same turning faces (`draw_face`):

* **The box** (`draw_box_gba`): cardboard, printed to every edge (no plastic rim), 0.17 as deep
  as it is wide, the spine picture on both sides. The front picture brings the silver GAME BOY
  ADVANCE band; without one, a stand-in in the game's colour with the band drawn on.
* **Inside** (`draw_inside_gba`): the booklet (the manual's cover, or a stand-in with the band)
  beside the white cardboard insert, the cartridge in its window, as a real boxed game's photos show.
* **The cartridge** (`draw_cart_gba`): a 3D block, 57.5 x 35 x 8 mm, that turns like the box
  (the Circle Pad; R turns it over). Its front and back are photos of a real
  cartridge, cut out (`out/gba/cart_shell.png`, `cart_back.png`, ignored by git) and made into
  `box/gba_cart.tex` and `box/gba_back.tex` (256x256 RGBA8) by `tools/boxtool/gbacart.py`. The
  front's label is a transparent window: behind it the game's box front, without its silver
  band, cut to the window's shape (`label_of`). With an EmuMovies Game Media picture of the
  cartridge (a straight-on render with the real label, from `gbacart.pak`: `art.c` gives a GBA
  game's ART_CART from there), that is the front instead; nearly every GBA game has one.
* In the carousel and grid, a GBA game without art gets the band and the purple corner down the
  left of its stand-in card, where a DS one has a white strip along the top.

## What it doesn't do (yet)

Save states (RetroAchievements' hardcore rules forbid loading them; ours are local, so they
could come); fast-forward; the GBA's link cable; rumble and tilt cartridges; per-game screen
settings; colour correction (gpSP has it, at a cost).
